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
# Source: py/samp_usdedit/test_stage.py
#

"""Tests of the edit record, of the stage and the composer, and of the factory and
its carts, on a two-file scene built in a temp dir: a chair asset with one mesh,
and a set that places it as a component."""

import json
import math
import os
import tempfile
import types
import unittest

from pxr import Gf, Kind, Sdf, Usd, UsdGeom

import numpy
from gen import algo_gen, x2_gen

import cart
import compose
import dispatch
import env
import factory
import grid
import record
import stage
import writer

CHAIR = '/Set/Props_grp/Chair_1'


def build_base(dirname):
    """Write the chair asset and the set into DIRNAME, and return the set's path."""
    asset = os.path.join(dirname, 'Chair.usda')
    s = Usd.Stage.CreateNew(asset)
    root = UsdGeom.Xform.Define(s, '/Chair')
    s.SetDefaultPrim(root.GetPrim())
    Usd.ModelAPI(root.GetPrim()).SetKind(Kind.Tokens.component)
    UsdGeom.Mesh.Define(s, '/Chair/Geom')
    s.Save()
    base = os.path.join(dirname, 'set.usda')
    s = Usd.Stage.CreateNew(base)
    UsdGeom.Xform.Define(s, '/Set')
    UsdGeom.Xform.Define(s, '/Set/Props_grp')
    chair = UsdGeom.Xform.Define(s, CHAIR)
    chair.GetPrim().GetReferences().AddReference('./Chair.usda')
    chair.AddTranslateOp().Set(Gf.Vec3d(1, 0, 0))
    Usd.ModelAPI(chair.GetPrim()).SetKind(Kind.Tokens.component)
    s.Save()
    return base


class Stage(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.base = build_base(self.tmp.name)
        self.k = stage.Stage(self.base)

    def tearDown(self):
        self.tmp.cleanup()

    def translate(self, k):
        """The translation of the chair's world transform in stage K."""
        xf = UsdGeom.Xformable(k.stage.GetPrimAtPath(CHAIR)).ComputeLocalToWorldTransform(Usd.TimeCode.Default())
        return list(xf.ExtractTranslation())

    def value(self, key):
        """The value of the view row under KEY once every row is reported, or None."""
        self.k.all_rows()
        row = self.k.row.get(key)
        return None if row is None else row['v']

    def move(self, x):
        """The layout record that moves the chair to X."""
        return (record.make_key(CHAIR + '.xformOp:translate', 'default'),
                record.make_value('double3', [x, 0, 0]))

    def test_a_move_reports_the_translate_alone(self):
        """Report every row, fold a layout move, and check that the one row it moves
        is the chair's translate, holding the new value."""
        self.k.all_rows()
        self.k.fold('layout', *self.move(5))
        self.assertEqual(self.k.take_changed(), [(CHAIR + '.xformOp:translate', {'v': [5, 0, 0]})])
        self.assertEqual(self.translate(self.k), [5, 0, 0])

    def test_value_edits_report_what_a_full_rebuild_does(self):
        """Fold each kind of row twice, so the second fold edits a value alone, and
        check that each take_changed reports the edited row and that a rebuild of
        every row afterwards finds no row it missed:
        1. Move the chair; paint its mesh; set and clear its owner; hide it; move
           the group above it.
        2. Fold each edit again with a new value, then clear the owner, which deletes its row."""
        group = '/Set/Props_grp'
        edits = [('layout', CHAIR + '.xformOp:translate', 'double3', [[5, 0, 0], [6, 0, 0]]),
                 ('look', CHAIR + '/Geom.primvars:displayColor', 'color3f[]', [[[1, 0, 0]], [[0, 1, 0]]]),
                 ('layout', CHAIR + '.' + record.OWNER, 'string', ['ann', 'max']),
                 ('layout', CHAIR + '.visibility', 'token', ['invisible', 'inherited']),
                 ('layout', group + '.xformOp:translate', 'double3', [[0, 2, 0], [0, 3, 0]])]
        self.k.all_rows()
        for i in range(2):
            for layer, path, typ, values in edits:
                self.k.fold(layer, record.make_key(path, 'default'), record.make_value(typ, values[i]))
                self.assertIn(path, [k for k, _ in self.k.take_changed()])
                self.assertEqual(self.k._moved(sorted(self.k.component), every=True), [])
        self.k.fold('layout', record.make_key(CHAIR + '.' + record.OWNER, 'default'), record.make_value('string', ''))
        self.assertEqual(self.k.take_changed(), [(CHAIR + '.' + record.OWNER, None)])
        self.assertEqual(self.k._moved(sorted(self.k.component), every=True), [])

    def test_move_adds_the_translate_op(self):
        """Move a component that has no translate op the way a browser does, and
        check that the move takes once the op order names the translate:
        1. Fold an empty xformOpOrder; check that its row is empty and the chair
           stands at the origin.
        2. Fold a move; check that the translate's row holds it and the chair stays
           at the origin.
        3. Fold an xformOpOrder that names the translate; check that its row names
           it and that the chair stands where the move put it."""
        order = record.make_key(CHAIR + '.xformOpOrder', 'default')
        self.k.fold('layout', order, record.make_value('token[]', []))
        self.assertEqual(self.value(CHAIR + '.xformOpOrder'), [])
        self.assertEqual(self.translate(self.k), [0, 0, 0])
        self.k.fold('layout', *self.move(5))
        self.assertEqual(self.value(CHAIR + '.xformOp:translate'), [5, 0, 0])
        self.assertEqual(self.translate(self.k), [0, 0, 0])
        self.k.fold('layout', order, record.make_value('token[]', ['xformOp:translate']))
        self.assertEqual(self.value(CHAIR + '.xformOpOrder'), ['xformOp:translate'])
        self.assertEqual(self.translate(self.k), [5, 0, 0])

    def test_unmoved_rows_stay_unreported(self):
        """Report every row, then fold a doc string into the empty layer, which adds
        an over on the chair's ancestor, and check that it reports nothing; then
        fold a move, and check that the translate's row is the one reported."""
        keys = [k for k, _ in self.k.all_rows()]
        self.assertEqual(keys, [CHAIR, CHAIR + '.xformOp:translate', CHAIR + '.xformOpOrder'])
        self.k.fold('look', record.make_key('/Set.doc', 'default'),
                    record.make_value('string', 'notes'))
        self.assertEqual(self.k.take_changed(), [])
        self.k.fold('layout', *self.move(5))
        self.assertEqual([k for k, _ in self.k.take_changed()], [CHAIR + '.xformOp:translate'])

    def test_a_move_of_a_prim_above_reports_its_op_alone(self):
        """Report every row, fold a translate on the props group above the chair,
        and check that the group's translate is the row reported, and that the
        chair's world transform moves with it."""
        self.k.all_rows()
        group = '/Set/Props_grp'
        self.k.fold('layout', record.make_key(group + '.xformOp:translate', 'default'), record.make_value('double3', [0, 2, 0]))
        self.k.fold('layout', record.make_key(group + '.xformOpOrder', 'default'), record.make_value('token[]', ['xformOp:translate']))
        self.assertEqual([k for k, _ in self.k.take_changed()], [group + '.xformOp:translate', group + '.xformOpOrder'])
        self.assertEqual(self.translate(self.k), [1, 2, 0])

    def test_delete_restores_the_base_value(self):
        """Fold a move and then a delete of its key, and check that the chair
        returns to where the base file puts it, and its row with it."""
        key, value = self.move(5)
        self.k.fold('layout', key, value)
        self.k.fold('layout', key, None)
        self.assertEqual(self.translate(self.k), [1, 0, 0])
        self.assertEqual(self.value(CHAIR + '.xformOp:translate'), [1, 0, 0])

    def test_color_from_a_shared_layer_reaches_the_row(self):
        """Fold a look record on the chair's mesh, and check that the mesh's
        displayColor row holds the color."""
        self.k.fold('look', record.make_key(CHAIR + '/Geom.primvars:displayColor', 'default'),
                    record.make_value('color3f[]', [[1, 0, 0]]))
        self.assertEqual(self.value(CHAIR + '/Geom.primvars:displayColor'), [[1, 0, 0]])

    def test_layer_order_leaves_the_result_alone(self):
        """Fold one move and one color in both orders, and check that the two
        stages give the same rows."""
        color = (record.make_key(CHAIR + '/Geom.primvars:displayColor', 'default'),
                 record.make_value('color3f[]', [[0, 1, 0]]))
        other = stage.Stage(self.base)
        self.k.fold('layout', *self.move(7))
        self.k.fold('look', *color)
        other.fold('look', *color)
        other.fold('layout', *self.move(7))
        self.assertEqual(self.k.all_rows(), other.all_rows())

    def test_spec_delete_then_child_edit_authors_an_over(self):
        """Fold a move, delete the chair's spec in the layout layer, then move it
        again, and check that the second move lands on a fresh over."""
        self.k.fold('layout', *self.move(5))
        self.k.fold('layout', record.make_key(CHAIR, record.SPEC), None)
        self.assertEqual(self.translate(self.k), [1, 0, 0])
        self.k.fold('layout', *self.move(9))
        self.assertEqual(self.k.layer['layout'].GetPrimAtPath(CHAIR).specifier, Sdf.SpecifierOver)
        self.assertEqual(self.translate(self.k), [9, 0, 0])

    def test_reference_item_adds_a_prop(self):
        """Create a second chair spec and add the chair asset as a reference item,
        and check that it composes and its prim row names the asset; then drop the
        reference, and check that the prim row reports the chair gone."""
        path = '/Set/Props_grp/Chair_2'
        self.k.all_rows()
        self.k.fold('layout', record.make_key(path, record.SPEC),
                    record.make_value('', None, specifier='def', typeName='Xform'))
        self.k.fold('layout', record.make_key(path, 'references', './Chair.usda'),
                    record.make_value('', None))
        self.assertTrue(self.k.stage.GetPrimAtPath(path + '/Geom'))
        self.assertEqual(self.k.take_changed(), [(path, {'v': {'asset': './Chair.usda'}})])
        self.k.fold('layout', record.make_key(path, 'references', './Chair.usda'), None)
        self.assertFalse(self.k.stage.GetPrimAtPath(path + '/Geom'))
        self.assertEqual(self.k.take_changed(), [(path, None)])

    def test_a_change_reaches_the_components_a_scan_finds(self):
        """Add props Chair_2 and Chair_22, whose names share a prefix, and check
        that the components a change at each of several prims reaches are those
        that a scan of every component finds: the ones at or under the prim, and
        the one holding it."""
        for name in ('Chair_2', 'Chair_22'):
            path = '/Set/Props_grp/' + name
            self.k.fold('layout', record.make_key(path, record.SPEC),
                        record.make_value('', None, specifier='def', typeName='Xform'))
            self.k.fold('layout', record.make_key(path, 'references', './Chair.usda'), record.make_value('', None))
        self.k.take_changed()
        for text in (CHAIR, '/Set/Props_grp/Chair_2', '/Set/Props_grp/Chair_2/Geom', '/Set/Props_grp', '/Set', '/'):
            path = Sdf.Path(text)
            scan = {c for c in self.k.component if c.HasPrefix(path) or path.HasPrefix(c)}
            self.assertEqual(set(self.k._near(path)), scan, text)

    def test_a_prop_beside_keeps_its_rows_when_another_goes(self):
        """Add Chair_2 and Chair_22, whose names share a prefix, move both, report
        every row, then drop Chair_2's reference, and check that the rows reported
        gone are Chair_2's alone."""
        for name in ('Chair_2', 'Chair_22'):
            path = '/Set/Props_grp/' + name
            self.k.fold('layout', record.make_key(path, record.SPEC),
                        record.make_value('', None, specifier='def', typeName='Xform'))
            self.k.fold('layout', record.make_key(path, 'references', './Chair.usda'), record.make_value('', None))
            self.k.fold('layout', record.make_key(path + '.xformOp:translate', 'default'), record.make_value('double3', [3, 0, 0]))
        self.k.all_rows()
        gone = '/Set/Props_grp/Chair_2'
        self.k.fold('layout', record.make_key(gone, 'references', './Chair.usda'), None)
        self.assertEqual(self.k.take_changed(), [(gone, None), (gone + '.xformOp:translate', None)])

    def test_replay_reports_a_prop_it_added(self):
        """Report every row, fold the records that add a second chair without
        taking the changes, as a replay does, and check that the next full report
        holds the new chair's prim row alone."""
        path = '/Set/Props_grp/Chair_2'
        self.k.all_rows()
        self.k.fold('layout', record.make_key(path, record.SPEC),
                    record.make_value('', None, specifier='def', typeName='Xform'))
        self.k.fold('layout', record.make_key(path, 'references', './Chair.usda'),
                    record.make_value('', None))
        self.assertEqual([k for k, _ in self.k.all_rows()], [path])

    def test_added_layers_order_alike(self):
        """Move the chair in two added layers, meeting them in opposite orders in
        two stages, and check that the rows agree, that the layer that sorts
        first wins, and that a layout move overrides both."""
        other = stage.Stage(self.base)
        key = record.make_key(CHAIR + '.xformOp:translate', 'default')
        a = record.make_value('double3', [2, 0, 0])
        b = record.make_value('double3', [3, 0, 0])
        self.k.fold('anim', key, a)
        self.k.fold('blocking', key, b)
        other.fold('blocking', key, b)
        other.fold('anim', key, a)
        self.assertEqual(self.translate(self.k), [2, 0, 0])
        self.assertEqual(self.k.all_rows(), other.all_rows())
        self.k.fold('layout', *self.move(9))
        self.assertEqual(self.translate(self.k), [9, 0, 0])

    def test_deleting_every_key_empties_the_layer(self):
        """Add a second chair and move it, then delete its keys in sorted order,
        the spec before its reference item, and check that the layout layer holds
        no prim and that the chair's rows report it gone."""
        path = '/Set/Props_grp/Chair_2'
        recs = [(record.make_key(path, record.SPEC), record.make_value('', None, specifier='def', typeName='Xform')),
                (record.make_key(path, 'references', './Chair.usda'), record.make_value('', None)),
                (record.make_key(path + '.xformOp:translate', 'default'), record.make_value('double3', [4, 0, 0]))]
        for key, value in recs:
            self.k.fold('layout', key, value)
        self.k.all_rows()
        for key in sorted(k for k, _ in recs):
            self.k.fold('layout', key, None)
        self.assertEqual(list(self.k.layer['layout'].rootPrims), [])
        self.assertEqual(self.k.take_changed(), [(path, None), (path + '.xformOp:translate', None)])

    def test_full_report_deletes_a_seeded_row_whose_prop_is_gone(self):
        """Seed the rows of the chair and of a second chair that the layers no
        longer compose, as a restart reads them from the view, and check that the
        full report holds the deletes of the second chair's rows alone."""
        gone = '/Set/Props_grp/Chair_2'
        for key, row in stage.Stage(self.base).all_rows():
            self.k.seed(key, row)
        self.k.seed(gone, {'v': {'asset': './Chair.usda'}})
        self.k.seed(gone + '.xformOp:translate', {'v': [4, 0, 0]})
        self.assertEqual(self.k.all_rows(), [(gone, None), (gone + '.xformOp:translate', None)])

    def test_reference_items_stand_in_the_order_of_their_newest_set(self):
        """Add two reference items to a second chair, set the first one again, and
        check that it moved behind the second."""
        path = '/Set/Props_grp/Chair_2'
        for item in ('./Chair.usda', './Chair.usda</Chair>', './Chair.usda'):
            self.k.fold('layout', record.make_key(path, 'references', item), record.make_value('', None))
        items = self.k.layer['layout'].GetPrimAtPath(path).referenceList.prependedItems
        self.assertEqual([(r.assetPath, str(r.primPath)) for r in items], [('./Chair.usda', '/Chair'), ('./Chair.usda', '')])

    def test_values_take_json_forms(self):
        """Turn a matrix, a quaternion, a vector array and a token into JSON data,
        and check each form: a matrix row by row, a quaternion real part first.
        Then turn a quaternion's JSON back into its USD value, and check its parts."""
        m = Gf.Matrix4d(1).SetTranslate(Gf.Vec3d(1, 2, 3))
        self.assertEqual(stage.value_json(m)[12:15], [1, 2, 3])
        self.assertEqual(stage.value_json(Gf.Quatf(1, 0, 0, 0)), [1, 0, 0, 0])
        self.assertEqual(stage.value_json([Gf.Vec3f(1, 0, 0)]), [[1, 0, 0]])
        self.assertEqual(stage.value_json(UsdGeom.Tokens.invisible), 'invisible')
        q = record.to_usd(record.value('quatd', [0.5, 0.5, 0.5, 0.5]))
        self.assertEqual(stage.value_json(q), [0.5, 0.5, 0.5, 0.5])


class Events(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.comp = Recorder(build_base(self.tmp.name))
        self.comp.publish(self.comp.stage.all_rows())
        self.comp.out = []

    def tearDown(self):
        self.tmp.cleanup()

    def move(self, writer, n, x):
        """Apply event N of WRITER, a layout move of the chair to X."""
        event = record.make_event(writer, n, 'alice', 'layout', record.make_key(CHAIR + '.xformOp:translate', 'default'),
                                  record.value('double3', [x, 0, 0]))
        self.comp.apply(record.parse_event(event), 'test')

    def test_an_edit_event_publishes_its_row_with_its_id(self):
        """Apply a move of the chair, and check that one row goes out, the chair's
        translate, holding its value and the event's edit id and nothing else."""
        self.move('alice-s1', 3, 5)
        self.assertEqual([k for k, _ in self.comp.out], [CHAIR + '.xformOp:translate'])
        row = json.loads(self.comp.out[0][1])
        self.assertEqual(row, {'v': [5, 0, 0], 'edit': 'alice-s1-3'})

    def test_each_event_publishes_its_rows_at_once(self):
        """Move the chair, paint its mesh, then move it again, and check that each
        event publishes its row as it applies, stamped with its own edit id."""
        self.move('alice-s1', 0, 5)
        paint = record.make_event('bob-s1', 0, 'bob', 'look',
                                  record.make_key(CHAIR + '/Geom.primvars:displayColor', 'default'),
                                  record.value('color3f[]', [[1, 0, 0]]))
        self.comp.apply(record.parse_event(paint), 'test')
        self.move('alice-s1', 1, 6)
        out = [(k, json.loads(t)['edit']) for k, t in self.comp.out]
        self.assertEqual(out, [(CHAIR + '.xformOp:translate', 'alice-s1-0'),
                               (CHAIR + '/Geom.primvars:displayColor', 'bob-s1-0'),
                               (CHAIR + '.xformOp:translate', 'alice-s1-1')])

    def test_parse_event_takes_only_events(self):
        """Parse a demo event and four records that are none, and check that only
        the event comes back."""
        good = record.make_event('w', 0, 'a', 'layout', CHAIR + '{kind}', record.value('token', 'component'))
        self.assertEqual(record.parse_event(good.encode())['n'], 0)
        for bad in (b'\x01\x02', b'[1]', b'{"n":1,"key":"k"}', b'{"writer":"w","n":"1","key":"k"}'):
            self.assertIsNone(record.parse_event(bad))

    def test_parse_event_skips_a_record_the_parser_raises_on(self):
        """Parse 60,000 opening brackets, which a JSON parser refuses by recursing
        too deep, and check that the record is skipped and nothing escapes."""
        self.assertIsNone(record.parse_event(b'[' * 60000))

    def test_an_event_with_a_number_that_is_not_finite_is_skipped(self):
        """Parse three moves whose values hold NaN, Infinity and 1e999, and check
        that each is skipped, so the view carries no value a browser refuses."""
        for v in ('NaN', 'Infinity', '1e999'):
            text = '{"writer":"w","n":1,"author":"a","layer":"layout","key":"k","value":{"type":"double3","v":[%s,0,0]}}' % v
            self.assertIsNone(record.parse_event(text))

    def test_a_number_that_overflows_its_float_type_is_refused(self):
        """Apply a float3 move of the chair to 1e39 and a float of 1e39, each
        finite as a double and infinite as a float, and check that neither
        publishes a row and both count as errors."""
        key = record.make_key(CHAIR + '.xformOp:translate', 'default')
        for n, value in enumerate((record.value('float3', [1e39, 0, 0]), record.value('float', 1e39))):
            event = record.make_event('alice-s1', n, 'alice', 'layout', key, value)
            self.comp.apply(record.parse_event(event), 'test')
        self.assertEqual((self.comp.out, self.comp.nerr), ([], 2))

    def test_an_event_over_max_event_is_skipped(self):
        """Parse a cart's run that avoids 200 floor boxes, and two events of more than
        MAX_EVENT bytes, one with a long value and one with a long writer.  Check
        that the run parses and that both long events are skipped."""
        key = record.make_key(CHAIR + '.xformOp:pad', 'default')
        run = json.dumps({'task': 1, 'avoid': [[12.345, -6.789, 0.412, 0.31, 37.5]] * 200})
        event = record.make_event('w', 0, 'a', 'layout', key, record.value('string', run))
        self.assertGreater(len(event), 4096)
        self.assertIsNotNone(record.parse_event(event.encode()))
        for writer, v in (('w', '\U0001F600' * record.MAX_EVENT), ('€' * record.MAX_EVENT, 'x')):
            event = record.make_event(writer, 0, 'a', 'layout', key, record.value('string', v))
            self.assertIsNone(record.parse_event(event.encode()))

    def test_a_path_deeper_than_max_depth_is_refused(self):
        """Apply a visibility edit 30 prims deep, and check that it counts as an
        error and leaves the layout layer empty, then that a move after it still
        publishes."""
        deep = '/World' + '/a' * 30
        event = record.make_event('w', 0, 'a', 'layout', record.make_key(deep + '.visibility', 'default'),
                                  record.value('token', 'invisible'))
        self.comp.apply(record.parse_event(event), 'test')
        self.assertEqual((self.comp.out, self.comp.nerr), ([], 1))
        self.assertFalse(self.comp.stage.layer['layout'].pseudoRoot.nameChildren)
        self.move('alice-s1', 1, 5)
        self.assertEqual([k for k, _ in self.comp.out], [CHAIR + '.xformOp:translate'])

    def test_a_layer_name_outside_the_pattern_is_refused(self):
        """Apply edits to the layers "a\\nb" and "x/../evil", and check that both
        count as errors and add no layer, then that an edit to a new layer "extra"
        still applies."""
        key = record.make_key(CHAIR + '.xformOp:translate', 'default')
        for name in ('a\nb', 'x/../evil', 'extra'):
            event = record.make_event('w', 0, 'a', name, key, record.value('double3', [1, 0, 0]))
            self.comp.apply(record.parse_event(event), 'test')
        self.assertEqual(self.comp.nerr, 2)
        self.assertEqual(sorted(self.comp.stage.layer), sorted(stage.LAYERS + ('extra',)))

    def test_a_type_name_that_would_not_load_is_refused(self):
        """Set the chair's typeName to "A B", which Sdf writes unquoted, and check
        that the edit counts as an error and the state still loads."""
        event = record.make_event('w', 0, 'a', 'layout', record.make_key(CHAIR, 'typeName'), record.value('token', 'A B'))
        self.comp.apply(record.parse_event(event), 'test')
        self.assertEqual(self.comp.nerr, 1)
        self.assertEqual(compose.unloadable(self.comp.state()['layers']), '')

    def test_a_snapshot_that_would_not_load_is_refused(self):
        """Author the chair's typeName "A B" into the layout layer past the composer's
        check, and check that unloadable names the layer and the token Sdf refused,
        and that a snapshot asked for then raises and publishes no piece."""
        with tempfile.TemporaryDirectory() as tmp:
            base = os.path.join(tmp, 'factory.usda')
            st = Usd.Stage.CreateNew(base)
            factory.build(st)
            st.Save()
            comp = compose.X2Composer(SnapConn(), base, 0)
            comp.conn.comp = comp
            self.assertEqual(compose.unloadable(comp.state()['layers']), '')
            Sdf.CreatePrimInLayer(comp.stage.layer['layout'], factory.box_path(0, 0)).typeName = 'A B'
            why = compose.unloadable(comp.state()['layers'])
            self.assertIn('layer:layout', why)
            self.assertIn('A B', why)
            with self.assertRaises(ValueError):
                comp.conn.on_snap()
            self.assertEqual(comp.conn.pieces, [])


GRID = grid.Grid(factory.solids())


def task_row(c, n, box):
    """Give the cart C the task N to fetch BOX, as the view's row of it."""
    c.row(c.path + '.' + record.TASK, json.dumps({'v': json.dumps({'id': n, 'box': box})}))


class Cart(unittest.TestCase):
    def test_a_task_row_that_no_cart_can_carry_out_is_skipped(self):
        """Give cart 1 and the dispatch task 1, then feed both task rows that a page
        could write: no box, a box of text, a box of a number, and a slot of text.
        Check that both keep task 1, and that the dispatch and the cart tick on."""
        c = cart.Cart(Log([], 'alice'), 0, 1.5, GRID)
        d = dispatch.Dispatch(Log([], env.NAME), GRID)
        good = {'id': 1, 'box': factory.stock_path(0)}
        key = c.path + '.' + record.TASK
        for reader in (c.row, d.row):
            reader(key, json.dumps({'v': json.dumps(good)}))
        for task in ({'id': 1000000}, {'id': 1000000, 'box': 'nothing'}, {'id': 1000000, 'box': 5},
                     dict(good, id=1000000, at=['a', 'b', 'c'])):
            self.assertIsNone(cart.task_of(json.dumps(task)))
            for reader in (c.row, d.row):
                reader(key, json.dumps({'v': json.dumps(task)}))
            self.assertEqual(c.task['id'], 1)
            self.assertEqual(d.cart[c.path]['task']['id'], 1)
        c.started = d.started = True
        d.tick(1e9)
        for i in range(30):
            c.tick(i / 30.0)

    def test_a_pose_beyond_the_warehouse_is_skipped(self):
        """Feed the dispatch and env a box and a cart at 5e307 m, and an orient too
        short to scale, then tick both, and check that neither raises and that
        both keep each pose where it stood."""
        d = dispatch.Dispatch(Log([], env.NAME), GRID)
        e = env.Env(Log([], env.NAME))
        box, cpath = factory.box_path(0, 0), factory.cart_path(0)
        far = json.dumps({'v': [5e307, 0, 0], 'edit': 'max-1'})
        short = json.dumps({'v': [1e-200, 0, 0, 0], 'edit': 'max-1'})
        before = (d.box[box]['at'], d.cart[cpath]['pose'], (e.box[box].x, e.box[box].y, e.box[box].z))
        for path in (box, cpath):
            d.row(path + '.xformOp:translate', far, 1e9)
            d.row(path + '.xformOp:orient', short, 1e9)
        e.row(box + '.xformOp:translate', far, False, 1e9)
        e.row(box + '.xformOp:orient', short, False, 1e9)
        self.assertEqual((d.box[box]['at'], d.cart[cpath]['pose'], (e.box[box].x, e.box[box].y, e.box[box].z)), before)
        self.assertTrue(numpy.all(numpy.isfinite(e.box[box].orient)))
        d.started = True
        d.tick(1e9)
        e.tick(1e9, 1 / 30.0)

    def test_a_cart_skips_another_cart_s_run_it_cannot_plan(self):
        """Give cart 1 a task, then feed it, as cart 2's run, rows that a page could
        write: no box, a text t0, a t0 too large for a float, a place of text, a
        zero speed, a wait at a fractional step, a wait of no length, a wait of
        hours, no task and an obstacle of two numbers.  Run cart 1 for 5 s after
        each, and check that it never raises and keeps its run."""
        c = cart.Cart(Log([], 'alice'), 0, 1.5, GRID)
        task_row(c, 1, factory.stock_path(0))
        other = factory.cart_path(1) + '.' + record.RUN
        good = {'task': 7, 'box': factory.stock_path(1), 'from': list(factory.home(1)), 't0': 0.0}
        notask = dict(good)
        del notask['task']
        bad = [{'task': 7, 't0': 0.0}, dict(good, t0='now'), dict(good, t0=10 ** 400), dict(good, at=['a', 'b', 'c']),
               dict(good, speed=0), dict(good, wait=[[1.5, 2.0]]), dict(good, wait=[[0, 0]]),
               dict(good, wait=[[0, 1e9]]), notask, dict(good, avoid=[[1.0, 2.0]])]
        t = 0.0
        for run in bad:
            c.row(other, json.dumps({'v': json.dumps(run)}))
            self.assertIsNone(c.other[factory.cart_path(1)]['run'])
            end = t + 5.0
            while t < end:
                c.tick(t)
                t += 1 / 30.0
            self.assertIsNotNone(c.run)

    def test_parts_move_no_faster_than_the_cart(self):
        """Sample the run of cart 1 that fetches the last stock box every 50 ms, and
        check that neither the cart nor the box ever moves farther in one sample
        than the cart drives in it."""
        plan = cart.Plan(GRID, factory.home(0), factory.stock_path(7), factory.BELT_DOCK[0], 1.5)
        prev = None
        t = 0.0
        while t < plan.end + 1:
            pose, _, place = plan.at(t)
            cur = [pose[:2]] + ([place[:3]] if place else [])
            if prev and len(prev) == len(cur):
                self.assertLessEqual(max(math.dist(a, b) for a, b in zip(prev, cur)), 1.5 * 0.05 + 1e-6)
            prev = cur
            t += 0.05

    def test_a_run_puts_the_box_on_the_belt(self):
        """Plan the run of each cart from its home for every cube, and of the first
        cart for every shelf box, and check that the box leaves its slot, stands on
        the cart's dock of the belt at the end of its last slide, and that the cart
        holds no box once the run ended."""
        for lane in range(len(factory.WRITER)):
            belt = factory.BELT_DOCK[lane]
            for box in factory.PICK if lane == 0 else factory.CUBE:
                slot = factory.PICK[box]
                plan = cart.Plan(GRID, factory.home(lane), box, belt, factory.SPEED[lane])
                first = next(s for s in plan.steps if s.move)
                last = [s for s in plan.steps if s.move][-1]
                self.assertEqual(first.src[:3], slot.place)
                self.assertEqual(tuple(round(v, 6) for v in last.dst[:3]), belt.place)
                self.assertEqual(plan.at(plan.end)[1:], (None, None))

    def test_carts_keep_clear_of_the_fixed_parts(self):
        """Write the warehouse to a stage and take the bounds of every mesh of its
        fixed parts that rises off the floor.  Sample the run of each cart from its
        home for every cube, and of the first cart for every shelf box, every 0.2 s,
        and check that the cart's middle stays more than half a cart length from
        every one of them."""
        st = Usd.Stage.CreateInMemory()
        factory.build(st)
        cache = UsdGeom.BBoxCache(Usd.TimeCode.Default(), ['default'])
        moving = {factory.cart_path(i) for i in range(len(factory.WRITER))} | set(factory.boxes())
        pad = factory.CART_LEN / 2
        rects = []
        for p in st.Traverse():
            if p.IsA(UsdGeom.Mesh) and str(p.GetParent().GetPath()) not in moving:
                r = cache.ComputeWorldBound(p).ComputeAlignedRange()
                if r.GetMax()[2] > 0.05:
                    rects.append((r.GetMin()[0] - pad, r.GetMax()[0] + pad, r.GetMin()[1] - pad, r.GetMax()[1] + pad))
        rects = numpy.array(rects)
        for lane in range(len(factory.WRITER)):
            for box in factory.PICK if lane == 0 else factory.CUBE:
                plan = cart.Plan(GRID, factory.home(lane), box, factory.BELT_DOCK[lane], 1.5)
                for t in numpy.arange(0.0, plan.end, 0.2):
                    x, y, _ = plan.at(t)[0]
                    hit = (rects[:, 0] < x) & (x < rects[:, 1]) & (rects[:, 2] < y) & (y < rects[:, 3])
                    self.assertFalse(hit.any(), 'cart %d at %.2f,%.2f, %.1f s into the run for %s' % (lane + 1, x, y, t, box))

    def test_a_stopped_cart_hides_with_its_box_and_shows_again(self):
        """Feed the edits of cart 1 to a composer of the warehouse, and check that a
        stop hides the cart and the box it carries, and that a start shows them:
        1. Give the cart a task, and tick it at a moment when it carries the box.
        2. Hide it; check that the composer publishes the cart and that box as
           invisible, and leaves the other boxes alone.
        3. Start a cart of the same writer from the view's rows, show it, and tick
           it at the same moment; check that the cart and the box publish as
           inherited, and that both stand where the first cart had them."""
        with tempfile.TemporaryDirectory() as tmp:
            base = os.path.join(tmp, 'factory.usda')
            st = Usd.Stage.CreateNew(base)
            factory.build(st)
            st.Save()
            comp = Recorder(base)
            comp.publish(comp.stage.all_rows())
            c = cart.Cart(Into(comp, 'alice'), 0, 1.2, GRID)
            box = factory.box_path(0, 1)
            task_row(c, 1, box)
            c.started = True
            c.tick(100.0)
            t = 100.0 + next(s for s in c.plan.steps if s.carry).t0 + 0.5
            c.tick(t)
            self.assertEqual(c.holding, box)
            comp.out = []
            c.hide()
            vis = {k: json.loads(v)['v'] for k, v in comp.out if k.endswith('.visibility')}
            self.assertEqual(vis, {c.path + '.visibility': 'invisible', box + '.visibility': 'invisible'})
            again = cart.Cart(Into(comp, 'alice'), 0, 1.2, GRID)
            for key, row in comp.stage.row.items():
                again.row(key, json.dumps(row))
            again.started = True
            comp.out = []
            again.show()
            again.tick(t)
            vis = {k: json.loads(v)['v'] for k, v in comp.out if k.endswith('.visibility')}
            self.assertEqual(vis, {c.path + '.visibility': 'inherited', box + '.visibility': 'inherited'})
            moved = [k for k in again.last if 'xformOp:' in k]
            self.assertEqual(len(moved), 4)
            self.assertEqual({k: again.last[k] for k in moved}, {k: c.last[k] for k in moved})

    def test_a_cart_holds_the_box_of_its_run_while_it_carries_it(self):
        """Give cart 1 the task to fetch a box, run it to its end, and check that it
        claims the box as the slide off the slot starts, repeats the claim while it
        carries the box, and frees it once on the belt, publishes no place of a box it does not hold, and writes the run
        as ended.  Then give it a task whose box a visitor holds, and check that
        it ends that run without a claim."""
        log = []
        c = cart.Cart(Log(log, 'alice'), 0, 1.5, GRID)
        own = lambda e: e['key'].endswith(record.OWNER + '{default}')
        runs = lambda: [json.loads(e['value']['v']) for e in log if e['key'].endswith(record.RUN + '{default}')]
        box = factory.stock_path(0)
        task_row(c, 1, box)
        t = 0.0
        held = None
        while not runs() or 't0' in runs()[-1]:
            n = len(log)
            c.tick(t)
            for e in log[n:]:
                path = e['key'].split('.', 1)[0]
                if own(e):
                    held = path if e['value'] else None
                elif path != c.path:
                    self.assertEqual(path, held)
            t += 0.05
        self.assertLess(t, 60.0)
        claims = [(e['key'].split('.', 1)[0], bool(e['value'])) for e in log if own(e)]
        self.assertEqual(sorted(set(claims[:-1])) + claims[-1:], [(box, True), (box, False)])
        self.assertEqual(runs()[-1], {'task': 1})
        log.clear()
        other = factory.stock_path(1)
        c.row(other + '.' + record.OWNER, json.dumps({'v': 'max'}))
        task_row(c, 2, other)
        while not runs() or 't0' in runs()[-1]:
            c.tick(t)
            t += 0.05
        self.assertEqual([e for e in log if own(e)], [])
        self.assertEqual(runs()[-1], {'task': 2})

    def test_a_loaded_cart_that_cannot_replan_keeps_its_claim(self):
        """Run cart 1 until it carries its box, then make every replan fail, and
        check that the cart claims the box again within every lease:
        1. Give cart 1 a task, and run it until it holds its box.
        2. Make each start hold the task, and hold the run where the cart stands.
        3. Run the cart for 20 s, and check that it still holds the box and that
           no gap between its claims reaches LEASE_SEC."""
        log = []
        c = cart.Cart(Log(log, 'alice'), 0, 1.5, GRID)
        box = factory.stock_path(0)
        own = record.make_key(box + '.' + record.OWNER, 'default')
        task_row(c, 1, box)
        t = 0.0
        while c.holding is None and t < 60.0:
            c.tick(t)
            t += 1 / 30.0
        self.assertEqual(c.holding, box)
        c.start = lambda now, loaded=False: c.hold(now)
        c.hold(t)
        claims = [t]
        end = t + 20.0
        while t < end:
            n = len(log)
            c.tick(t)
            if any(e['key'] == own and e['value'] for e in log[n:]):
                claims.append(t)
            t += 1 / 30.0
        self.assertFalse(c.running())
        self.assertEqual(c.holding, box)
        gaps = [b - a for a, b in zip(claims, claims[1:] + [t])]
        self.assertLess(max(gaps), record.LEASE_SEC)

    def test_a_cart_whose_task_is_deleted_stops_at_a_replan(self):
        """Run cart 1 on its task, delete the task row, and make the next tick
        call for a replan; check that the cart ends its run where it stands:
        1. Give cart 1 a task, and run it for 2 s.
        2. Delete its task row, and make blocked() report a box ahead.
        3. Tick once, and check that the run ended marked hold."""
        c = cart.Cart(Log([], 'alice'), 0, 1.5, GRID)
        task_row(c, 1, factory.stock_path(0))
        t = 0.0
        while t < 2.0:
            c.tick(t)
            t += 1 / 30.0
        self.assertTrue(c.running())
        c.row(c.path + '.' + record.TASK, None)
        self.assertIsNone(c.task)
        c.blocked = lambda t: True
        c.tick(t)
        self.assertFalse(c.running())
        self.assertTrue(c.run.get('hold'))

    def test_a_slot_off_the_floor_is_skipped(self):
        """Feed cart 1 a task and another cart's run whose box stands 500 m off the
        floor, and check that the cart skips both and ticks on, and that the grid
        answers a slot search for a box far from every part."""
        c = cart.Cart(Log([], 'alice'), 0, 1.5, GRID)
        far = {'id': 1, 'box': factory.stock_path(0), 'at': [500.0, 0.0, 0.5]}
        c.row(c.path + '.' + record.TASK, json.dumps({'v': json.dumps(far)}))
        self.assertIsNone(c.task)
        run = {'task': 1, 'box': factory.stock_path(0), 't0': 1.0, 'from': [0.0, 0.0, 0.0],
               'speed': 1.5, 'at': [500.0, 0.0, 0.5]}
        self.assertIsNone(cart.run_of(json.dumps(run)))
        for t in range(30):
            c.tick(t / 30.0)
        self.assertEqual(GRID.slots([500.0, 0.0, 0.5], [500.0, 0.0, 0.4, 0.4, 0.0])[0], [])

    def test_a_cart_waits_at_the_belt_while_a_box_takes_its_place(self):
        """Run cart 1 with a box standing on the belt where cart 1 puts its own, and
        check that the cart waits at the belt until that box goes:
        1. Stand another box on the belt at the place of cart 1's belt slot.
        2. Give cart 1 a task, and run it for 40 s.
        3. Check that it still holds its box, published waits in its run, and
           claimed the box again within every lease while it stood.
        4. Move the other box 2 m north along the belt, and run the cart on.
        5. Check that the cart freed its box once the other box went, and ended
           the run."""
        log = []
        c = cart.Cart(Log(log, 'alice'), 0, 1.5, GRID)
        box, other = factory.stock_path(0), factory.stock_path(1)
        place = factory.BELT_DOCK[0].place
        c.row(other + '.xformOp:translate', json.dumps({'v': list(place)}))
        runs = lambda: [json.loads(e['value']['v']) for e in log if e['key'].endswith(record.RUN + '{default}')]
        own = record.make_key(box + '.' + record.OWNER, 'default')
        frees = lambda: [e for e in log if e['key'] == own and not e['value']]
        task_row(c, 1, box)
        t = 0.0
        claims = []
        while t < 40.0:
            n = len(log)
            c.tick(t)
            if any(e['key'] == own and e['value'] for e in log[n:]):
                claims.append(t)
            t += 1 / 30.0
        self.assertEqual(c.holding, box)
        gaps = [b - a for a, b in zip(claims, claims[1:] + [t])]
        self.assertLess(max(gaps), record.LEASE_SEC)
        self.assertTrue(runs()[-1].get('wait'))
        self.assertEqual(frees(), [])
        c.row(other + '.xformOp:translate', json.dumps({'v': [place[0], place[1] + 2.0, place[2]]}))
        moved = t
        while 't0' in runs()[-1] and t < moved + 20.0:
            c.tick(t)
            t += 1 / 30.0
        self.assertEqual(len(frees()), 1)
        self.assertEqual(runs()[-1], {'task': 1})

    def test_a_cart_drops_its_run_to_a_pick_box_for_a_box_on_the_floor(self):
        """Run cart 1 to a pick box for 1 s, give it a task of a box on the floor, and
        check that it starts a run of the new task from where it stood, and that it
        never claimed the pick box."""
        log = []
        c = cart.Cart(Log(log, 'alice'), 0, 1.5, GRID)
        runs = lambda: [json.loads(e['value']['v']) for e in log if e['key'].endswith(record.RUN + '{default}')]
        task_row(c, 1, factory.stock_path(0))
        t = 0.0
        while t < 1.0:
            c.tick(t)
            t += 1 / 30.0
        shelf = '/factory/box_rack_n2_0_1'
        c.row(c.path + '.' + record.TASK, json.dumps({'v': json.dumps({'id': 2, 'box': shelf, 'at': [0.0, -2.0, 0.0]})}))
        c.tick(t)
        run = runs()[-1]
        self.assertEqual((run['task'], run['box'], run['at']), (2, shelf, [0.0, -2.0, 0.0]))
        self.assertNotEqual(run['from'][:2], list(factory.home(0)[:2]))
        self.assertEqual([e for e in log if e['key'].endswith(record.OWNER + '{default}')], [])

    def test_the_floor_follows_each_move_of_a_box(self):
        """Put a shelf box in the aisle, check that the cart lists it on the floor,
        put it back at its home, and check that the cart drops it from the floor;
        then turn it in the aisle and check that its rectangle turns with it."""
        c = cart.Cart(Log([], 'alice'), 0, 1.5, GRID)
        box = '/factory/box_rack_n2_0_1'
        home = factory.boxes()[box][0]
        at = lambda v: c.row(box + '.xformOp:translate', json.dumps({'v': v}))
        at([-1.0, -2.0, 0.0])
        self.assertEqual([p for p, _ in c.floor('')], [box])
        at(list(home))
        self.assertEqual(c.floor(''), [])
        at([-1.0, -2.0, 0.0])
        flat = c.floor('')[0][1]
        c.row(box + '.xformOp:orient', json.dumps({'v': record.orient_z(30.0)}))
        self.assertNotEqual(c.floor('')[0][1][4], flat[4])

    def test_a_run_whose_obstacles_close_every_way_has_no_plan(self):
        """Plan cart 2's run to box_1_1 around a cart in each of the two corridors
        that lead to its pick slot, and check that the run has no plan.  Drop
        either cart, and check that the plan keeps every leg on free cells."""
        run = {'box': '/factory/box_1_1', 'from': [10.55, 0.5, 0.0], 't0': 0.0, 'task': 1}
        west, north = [-17.12, 4.86, 0.72], [-8.86, 6.78, 0.72]
        run['avoid'] = [west, north]
        self.assertIsNone(cart.plan_of(GRID, run, factory.BELT_DOCK[1], 1.5))
        for avoid in ([west], [north]):
            run['avoid'] = avoid
            plan = cart.plan_of(GRID, run, factory.BELT_DOCK[1], 1.5)
            for s in plan.steps:
                if s.move is None and s.at[:2] != s.to[:2] and GRID.free(s.at) and GRID.free(s.to):
                    self.assertTrue(GRID.clear(s.at[:2], s.to[:2]), (avoid, s.at, s.to))

    def test_a_cart_holds_its_task_while_parked_carts_close_its_way(self):
        """Park a cart in each corridor that leads to cart 2's pick slot, give cart 2
        a task, tick it, and check that it publishes no run.  Then send one of the
        parked carts home, tick past RETRY_SEC, and check that cart 2 starts the
        run."""
        log = []
        c = cart.Cart(Log(log, 'bob'), 1, 1.5, GRID)
        c.pose = (10.55, 0.5, 0.0)
        runs = lambda: [json.loads(e['value']['v']) for e in log if e['key'].endswith(record.RUN + '{default}')]
        for k, at in ((0, [-17.12, 4.86, 0.0]), (2, [-8.86, 6.78, 0.0])):
            c.row(factory.cart_path(k) + '.xformOp:translate', json.dumps({'v': at}))
        task_row(c, 1, '/factory/box_1_1')
        c.tick(0.0)
        self.assertEqual([r for r in runs() if 't0' in r], [])
        c.row(factory.cart_path(2) + '.xformOp:translate', json.dumps({'v': list(factory.home(2)[:2]) + [0.0]}))
        c.tick(cart.RETRY_SEC / 2)
        self.assertEqual([r for r in runs() if 't0' in r], [])
        c.tick(cart.RETRY_SEC + 0.1)
        self.assertEqual([r['task'] for r in runs() if 't0' in r], [1])

    def test_a_cart_quits_a_task_it_stands_still_with(self):
        """Close every way to a cart's pick slot, and check that the cart quits the
        task once it stood still with it for STALL_SEC:
        1. Park carts 1 and 3 in the corridors to cart 2's pick slot, and give cart 2
           a task.
        2. Tick cart 2 each second up to just before STALL_SEC, and check that it
           publishes no run.
        3. Tick it past STALL_SEC, and check that its run is the task marked quit.
        4. Tick it once more, and check that it publishes nothing more."""
        log = []
        c = cart.Cart(Log(log, 'bob'), 1, 1.5, GRID)
        c.pose = (10.55, 0.5, 0.0)
        runs = lambda: [json.loads(e['value']['v']) for e in log if e['key'].endswith(record.RUN + '{default}')]
        for k, at in ((0, [-17.12, 4.86, 0.0]), (2, [-8.86, 6.78, 0.0])):
            c.row(factory.cart_path(k) + '.xformOp:translate', json.dumps({'v': at}))
        task_row(c, 1, '/factory/box_1_1')
        for t in range(int(cart.STALL_SEC)):
            c.tick(float(t))
        self.assertEqual(runs(), [])
        c.tick(cart.STALL_SEC + 0.1)
        self.assertEqual(runs(), [{'task': 1, 'quit': True}])
        n = len(log)
        c.tick(cart.STALL_SEC + 1.1)
        self.assertEqual(len(log), n)

    def test_a_cart_deep_in_a_gap_backs_out_to_where_it_turns(self):
        """Stand a cart 2.75 m deep in the gap between two rack rows, facing in, and
        check that its plan of a pick box backs it out along the gap to a point where
        it may turn, and then fetches the box."""
        at = (-5.675, 3.778, 180.0)
        self.assertFalse(GRID.free(at))
        plan = cart.Plan(GRID, at, factory.stock_path(1), factory.BELT_DOCK[1], 1.5)
        self.assertFalse(plan.noway)
        first = plan.steps[0]
        self.assertEqual(first.to[2], 180.0)
        self.assertTrue(GRID.free(first.to))
        self.assertGreater(first.to[0] - at[0], 2.0)

    def test_two_waits_before_a_step_plan_as_one_wait_of_their_sum(self):
        """Delay one plan by 0.5 s twice before step 3 and three times before its
        belt slide, as schedule and the belt wait do, merging the waits as add_wait
        does, and replay the merged waits on a second plan.  Check that the waits
        merge into three pairs and that both plans hold the same steps and poses."""
        a = cart.Plan(GRID, factory.home(0), factory.stock_path(0), factory.BELT_DOCK[0], 1.5)
        b = cart.Plan(GRID, factory.home(0), factory.stock_path(0), factory.BELT_DOCK[0], 1.5)
        waits = []
        for _ in range(2):
            a.delay(3, 0.5)
            cart.add_wait(waits, 3, 0.5)
        for _ in range(3):
            k = a.belt_k
            a.delay(k, 0.5)
            cart.add_wait(waits, k, 0.5)
        for k, sec in waits:
            b.delay(k, sec)
        self.assertEqual([sec for _, sec in waits], [1.0, 0.5, 1.0])
        self.assertEqual(len(a.steps), len(b.steps))
        self.assertAlmostEqual(a.end, b.end)
        for i in range(int(a.end / 0.25)):
            self.assertEqual(a.at(i * 0.25)[0], b.at(i * 0.25)[0])

    def test_overlap_keeps_the_gap_between_two_footprints(self):
        """Stand two carts end to end and side by side, and check that they overlap
        exactly when they come within the gap of each other."""
        L, W, gap = factory.CART_LEN, factory.CART_WIDE, cart.GAP
        self.assertTrue(cart.overlap((0, 0, 0), (L + gap * 0.5, 0, 0)))
        self.assertFalse(cart.overlap((0, 0, 0), (L + gap * 1.5, 0, 0)))
        self.assertTrue(cart.overlap((0, 0, 0), (0, W + gap * 0.5, 180)))
        self.assertFalse(cart.overlap((0, 0, 0), (0, W + gap * 1.5, 180)))
        self.assertFalse(cart.overlap((0, 0, 0), (0, (L + W) / 2 + gap * 1.5, 90)))

    def test_a_cart_waits_out_of_the_way_of_a_cart_that_crosses_its_corner(self):
        """Plan cart 1's run, let another cart cross the first corner of the plan
        that lies 3 m or more from the start just after cart 1 turns there, and
        check that the schedule makes cart 1 wait within WAIT_SEC and keeps the two
        carts apart for the whole run."""
        plan = cart.Plan(GRID, factory.home(0), factory.stock_path(0), factory.BELT_DOCK[0], 1.5)
        start = plan.steps[0].at
        k = next(k for k, s in enumerate(plan.steps)
                 if s.move is None and s.at[:2] == s.to[:2] and s.at[2] != s.to[2] and math.dist(s.at[:2], start[:2]) > 3.0)
        corner, tc = plan.steps[k].at, plan.steps[k].t0 + 0.5
        h = math.radians(corner[2] + 90.0)
        other = lambda t: (corner[0] + 1.5 * (t - tc) * math.cos(h), corner[1] + 1.5 * (t - tc) * math.sin(h), corner[2] + 90.0)
        self.assertTrue(any(cart.overlap(plan.at(i * cart.DT)[0], other(i * cart.DT)) for i in range(int(plan.end / cart.DT))))
        waits, blocker = cart.schedule(plan, [other])
        self.assertTrue(waits)
        self.assertIsNone(blocker)
        self.assertFalse(any(cart.overlap(plan.at(i * cart.DT)[0], other(i * cart.DT)) for i in range(int(plan.end / cart.DT) + 1)))


class Dispatch(unittest.TestCase):
    """The tasks that the dispatch gives the carts, published to a list."""

    def setUp(self):
        self.log = []
        self.d = dispatch.Dispatch(Log(self.log, env.NAME), GRID)

    def row(self, path, prop, v, t=0.0):
        """Take V as the view's row of PROP of the part at PATH, sequenced at T s."""
        self.d.row(path + '.' + prop, json.dumps({'v': v}), t)

    def tasks(self):
        """The task that each published edit gave a cart, by the cart's path."""
        return {e['key'].split('.', 1)[0]: json.loads(e['value']['v']) for e in self.log}

    def test_each_idle_cart_takes_the_box_nearest_to_it(self):
        """Lift every pick box but the stock's last two off their slots; put cart 3
        at the last one's approach; give cart 2 an open run.  Tick, and check that
        cart 3 gets the box at its approach and cart 1 the other, with ids above the
        largest in the view, and cart 2 nothing."""
        last = factory.stock_path(7)
        near = factory.stock_path(6)
        for path in factory.PICK:
            if path not in (last, near):
                self.row(path, 'xformOp:translate', [0.0, 0.0, 2.0], 5.0)
        self.row(last, 'visibility', 'inherited', 1.0)
        self.row(near, 'visibility', 'inherited', 2.0)
        self.row(factory.cart_path(2), 'xformOp:translate', list(factory.PICK[last].approach) + [0.0])
        self.row(factory.cart_path(1), record.TASK, json.dumps({'id': 41, 'box': factory.box_path(0, 0)}))
        self.row(factory.cart_path(1), record.RUN, json.dumps({'task': 41, 'box': factory.box_path(0, 0), 't0': 0.0, 'from': [0, 0, 0]}))
        self.assertEqual(self.d.tick(1e9), 2)
        self.assertEqual(self.tasks(), {factory.cart_path(2): {'id': 42, 'box': last},
                                        factory.cart_path(0): {'id': 43, 'box': near}})

    def test_a_cart_takes_the_nearest_box_before_one_that_waited_longer(self):
        """Give carts 2 and 3 open runs, and put cart 1 at the approach of the stock's
        last box, whose newest row came after every other box's.  Tick, and check
        that cart 1 gets that box."""
        last = factory.stock_path(7)
        self.row(last, 'visibility', 'inherited', 9.0)
        for lane in (1, 2):
            path, box = factory.cart_path(lane), factory.stock_path(lane)
            self.row(path, record.TASK, json.dumps({'id': 50 + lane, 'box': box}))
            self.row(path, record.RUN, json.dumps({'task': 50 + lane, 'box': box, 't0': 0.0, 'from': [0, 0, 0]}))
        self.row(factory.cart_path(0), 'xformOp:translate', list(factory.PICK[last].approach) + [0.0])
        self.assertEqual(self.d.tick(1e9), 1)
        self.assertEqual(self.tasks()[factory.cart_path(0)]['box'], last)

    def test_a_cart_takes_a_box_on_the_floor_before_a_nearer_pick_box(self):
        """Give carts 2 and 3 open runs, put cart 1 at the approach of a pick box,
        and drop a rack box on the floor at (0, -2).  Tick, and check that cart 1
        gets the box on the floor."""
        for lane in (1, 2):
            path, box = factory.cart_path(lane), factory.stock_path(lane)
            self.row(path, record.TASK, json.dumps({'id': 50 + lane, 'box': box}))
            self.row(path, record.RUN, json.dumps({'task': 50 + lane, 'box': box, 't0': 0.0, 'from': [0, 0, 0]}))
            self.row(box, record.OWNER, factory.WRITER[lane])
        self.row(factory.cart_path(0), 'xformOp:translate', list(factory.PICK[factory.stock_path(7)].approach) + [0.0])
        shelf = '/factory/box_rack_n2_0_1'
        self.row(shelf, 'xformOp:translate', [0.0, -2.0, 0.0], 1.0)
        self.assertEqual(self.d.tick(1e9), 1)
        self.assertEqual(self.tasks()[factory.cart_path(0)]['box'], shelf)

    def test_a_box_at_the_edge_of_a_pile_goes_to_a_cart_with_its_slot(self):
        """Give carts 2 and 3 open runs, and lay twelve rack boxes on the aisle floor
        in a 4 by 3 pile, 0.9 m apart.  Tick, and check that cart 1 gets a task of a
        box of the pile that names the slot, whose approach the cart reaches."""
        for lane in (1, 2):
            path, box = factory.cart_path(lane), factory.stock_path(lane)
            self.row(path, record.TASK, json.dumps({'id': 50 + lane, 'box': box}))
            self.row(path, record.RUN, json.dumps({'task': 50 + lane, 'box': box, 't0': 0.0, 'from': [0, 0, 0]}))
            self.row(box, record.OWNER, factory.WRITER[lane])
        pile = sorted(p for p in factory.boxes() if p.startswith('/factory/box_rack'))[:12]
        for k, p in enumerate(pile):
            self.row(p, 'xformOp:translate', [0.9 * (k % 4), -2.0 + 0.9 * (k // 4), 0.0], 1.0)
        self.assertEqual(self.d.tick(1e9), 1)
        task = self.tasks()[factory.cart_path(0)]
        self.assertIn(task['box'], pile)
        slot = cart.pick_of(GRID, task)
        self.assertEqual((list(slot.dock), list(slot.approach)), (task['dock'], task['approach']))
        ground = GRID.around([r for r in self.d.floor().values()])
        self.assertTrue(math.isfinite(self.d.reach(ground, factory.cart_path(0), slot)))

    def test_a_box_on_the_floor_takes_a_cart_on_its_way_to_a_pick_box(self):
        """Give every cart an open run to a pick box, and let a visitor hold the pick
        box of cart 1, then drop a box on the floor and tick, and check that the box
        on the floor goes to one of carts 2 and 3, with the place where it lies."""
        for lane in range(3):
            path, box = factory.cart_path(lane), factory.stock_path(lane)
            self.row(path, record.TASK, json.dumps({'id': 50 + lane, 'box': box}))
            self.row(path, record.RUN, json.dumps({'task': 50 + lane, 'box': box, 't0': 0.0, 'from': [0, 0, 0]}))
        self.row(factory.stock_path(0), record.OWNER, 'max')
        shelf = '/factory/box_rack_n2_0_1'
        self.row(shelf, 'xformOp:translate', [0.0, -2.0, 0.0], 1.0)
        self.assertEqual(self.d.tick(1e9), 1)
        (path, task), = self.tasks().items()
        self.assertIn(path, (factory.cart_path(1), factory.cart_path(2)))
        self.assertEqual((task['box'], task['at']), (shelf, [0.0, -2.0, 0.0]))

    def test_a_box_that_the_floor_boxes_wall_in_waits_until_a_way_opens(self):
        """Wall a box on the floor in with a ring of other floor boxes, and check that
        the dispatch gives it out only once a way leads to its slot:
        1. Drop a rack box at (0, -2), and twelve more on a ring 3.2 m around it.
        2. Tick, and check that the carts get ring boxes and not the walled-in box.
        3. Hide every ring box, and free the carts of their tasks.
        4. Tick, and check that a cart gets the walled-in box."""
        racks = sorted(p for p in factory.boxes() if p.startswith('/factory/box_rack'))
        mid, ring = racks[0], racks[1:13]
        self.row(mid, 'xformOp:translate', [0.0, -2.0, 0.0], 1.0)
        for k, p in enumerate(ring):
            a = 2 * math.pi * k / len(ring)
            self.row(p, 'xformOp:translate', [3.2 * math.cos(a), -2.0 + 3.2 * math.sin(a), 0.0], 1.0)
        self.assertEqual(self.d.tick(1e9), 3)
        boxes = {t['box'] for t in self.tasks().values()}
        self.assertNotIn(mid, boxes)
        self.assertTrue(boxes <= set(ring))
        for p in ring:
            self.row(p, 'visibility', 'invisible')
        for path, task in self.tasks().items():
            self.row(path, record.RUN, json.dumps({'task': task['id']}))
        self.log.clear()
        self.assertEqual(self.d.tick(1e9), 3)
        self.assertIn(mid, {t['box'] for t in self.tasks().values()})

    def test_a_quit_read_before_its_task_counts(self):
        """Feed cart 1's run, marked quit, before the task it quit, as a snapshot
        orders them, and check that the dispatch records the quit of that box."""
        shelf = '/factory/box_rack_n2_0_1'
        c1 = factory.cart_path(0)
        self.row(c1, record.RUN, json.dumps({'task': 60, 'quit': True}), 5.0)
        self.row(c1, record.TASK, json.dumps({'id': 60, 'box': shelf, 'at': [0.0, -2.0, 0.0]}), 5.0)
        self.assertEqual(self.d.cart[c1]['quit'], {shelf: 5.0})

    def test_a_cart_that_quit_a_box_gets_another_and_the_box_goes_to_another_cart(self):
        """Let cart 1 quit a box on the floor that every cart reaches, and check that
        the box goes to another cart and cart 1 gets a different one:
        1. Drop a rack box at (0, -2).
        2. Give cart 1 a task of it, and a run of that task marked quit.
        3. Tick, and check that every cart gets a task, the floor box to cart 2 or 3.
        4. Let cart 1 quit the box again while carts 2 and 3 carry their boxes, tick,
           and check that cart 1 gets another box.
        5. End cart 1's run, tick once QUIT_SEC has passed, and check that cart 1
           gets the floor box."""
        shelf = '/factory/box_rack_n2_0_1'
        self.row(shelf, 'xformOp:translate', [0.0, -2.0, 0.0], 1.0)
        c1 = factory.cart_path(0)
        self.row(c1, record.TASK, json.dumps({'id': 60, 'box': shelf, 'at': [0.0, -2.0, 0.0]}))
        self.row(c1, record.RUN, json.dumps({'task': 60, 'quit': True}), 1e9 - 1)
        self.assertEqual(self.d.tick(1e9), 3)
        tasks = self.tasks()
        self.assertNotEqual(tasks[c1]['box'], shelf)
        self.assertIn(shelf, [tasks[factory.cart_path(k)]['box'] for k in (1, 2)])
        self.row(c1, record.TASK, json.dumps({'id': 70, 'box': shelf, 'at': [0.0, -2.0, 0.0]}))
        self.row(c1, record.RUN, json.dumps({'task': 70, 'quit': True}), 1e9)
        for lane in (1, 2):
            path, box = factory.cart_path(lane), factory.stock_path(lane)
            self.row(path, record.TASK, json.dumps({'id': 80 + lane, 'box': box}))
            self.row(path, record.RUN, json.dumps({'task': 80 + lane, 'box': box, 't0': 0.0, 'from': [0, 0, 0]}))
            self.row(box, record.OWNER, factory.WRITER[lane])
        self.log.clear()
        self.assertEqual(self.d.tick(1e9 + 1), 1)
        self.assertNotEqual(self.tasks()[c1]['box'], shelf)
        self.row(c1, record.TASK, json.dumps({'id': 90, 'box': factory.stock_path(5)}))
        self.row(c1, record.RUN, json.dumps({'task': 90}))
        self.row(factory.stock_path(5), 'visibility', 'invisible')
        self.log.clear()
        self.assertEqual(self.d.tick(1e9 + dispatch.QUIT_SEC + 1), 1)
        self.assertEqual(self.tasks()[c1]['box'], shelf)

    def test_a_cart_gets_a_new_task_once_its_run_ended(self):
        """Tick once, and check that every cart gets a task.  Tick again, and check
        that none gets another.  Tell the dispatch that cart 1 started and ended its
        run, and check that it alone gets the next task, of a box no other open
        task names."""
        self.assertEqual(self.d.tick(1e9), 3)
        first = self.tasks()
        self.assertEqual(self.d.tick(1e9), 0)
        c1 = factory.cart_path(0)
        task = first[c1]
        self.row(c1, record.RUN, json.dumps({'task': task['id'], 'box': task['box'], 't0': 0.0, 'from': [0, 0, 0]}))
        self.assertEqual(self.d.tick(1e9), 0)
        self.row(c1, record.RUN, json.dumps({'task': task['id']}))
        self.row(task['box'], 'visibility', 'invisible')
        self.log.clear()
        self.assertEqual(self.d.tick(1e9), 1)
        nxt = self.tasks()[c1]
        self.assertNotIn(nxt['box'], [t['box'] for t in first.values()])

    def test_a_box_at_rest_on_the_floor_goes_first(self):
        """Drop a box of a rack shelf and a pick box on the floor, and check that
        the carts fetch both before any box of a pick slot:
        1. Put both boxes on the floor of the aisle south of the middle rack row.
        2. Tick within REST_SEC of the moves, and check that both wait.
        3. Tick REST_SEC later, and check that two carts get the two boxes, each
           task naming where its box lies, and the third cart a pick box."""
        shelf = '/factory/box_rack_n2_0_1'
        pick = factory.box_path(2, 0)
        self.row(shelf, 'xformOp:translate', [-1.0, -2.0, 0.0], 10.0)
        self.row(pick, 'xformOp:translate', [2.0, -2.0, 0.0], 10.0)
        self.assertEqual(self.d.tick(10.5), 3)
        self.assertNotIn('at', ''.join(json.dumps(t) for t in self.tasks().values()))
        self.d = dispatch.Dispatch(Log(self.log, env.NAME), GRID)
        self.log.clear()
        self.row(shelf, 'xformOp:translate', [-1.0, -2.0, 0.0], 10.0)
        self.row(pick, 'xformOp:translate', [2.0, -2.0, 0.0], 10.0)
        self.assertEqual(self.d.tick(10.0 + dispatch.REST_SEC), 3)
        at = {t['box']: t.get('at') for t in self.tasks().values()}
        self.assertEqual(at[shelf], [-1.0, -2.0, 0.0])
        self.assertEqual(at[pick], [2.0, -2.0, 0.0])
        self.assertEqual(len(at), 3)

    def test_a_stack_of_boxes_on_the_floor_goes_top_first(self):
        """Drop one rack box on the floor and stand a second one on it, and check
        that a tick gives a cart the top box at its height, and leaves the bottom
        box to wait.  Then take the top box away, and check that the next tick
        gives the bottom box."""
        bottom, top = '/factory/box_rack_n2_0_1', '/factory/box_rack_n2_0_2'
        self.row(bottom, 'xformOp:translate', [-1.0, -2.0, 0.0], 10.0)
        self.row(top, 'xformOp:translate', [-1.0, -2.0, 0.4], 10.0)
        self.d.tick(10.0 + dispatch.REST_SEC)
        at = {t['box']: t.get('at') for t in self.tasks().values()}
        self.assertEqual(at.get(top), [-1.0, -2.0, 0.4])
        self.assertNotIn(bottom, at)
        self.row(top, 'xformOp:translate', list(self.d.home[top]), 20.0)
        for c in self.d.cart.values():
            c['task'] = None
        self.log.clear()
        self.d.tick(20.0 + dispatch.REST_SEC)
        self.assertIn(bottom, {t['box'] for t in self.tasks().values()})

    def test_a_hidden_cart_gets_no_task_and_frees_its_box(self):
        """Hide cart 3, and check that only carts 1 and 2 get a task.  Then give cart
        1 the task of the box that hidden cart 3's task names, and check that the
        dispatch counts that box free while cart 3 hides."""
        self.row(factory.cart_path(2), 'visibility', 'invisible')
        self.row(factory.cart_path(2), record.TASK, json.dumps({'id': 1, 'box': factory.stock_path(0)}))
        self.assertEqual(self.d.tick(1e9), 2)
        self.assertEqual(set(self.tasks()), {factory.cart_path(0), factory.cart_path(1)})
        taken = {c['task']['box'] for c in self.d.cart.values() if c['visible'] and c['task'] and not self.d.idle(c)}
        self.assertTrue(self.d.free(factory.stock_path(0), taken))


class Grid(unittest.TestCase):
    def test_the_distance_fields_kept_stay_bounded(self):
        """Ask the grid and a grid around one obstacle for the fields toward more
        goal cells than grid.FIELDS, as spare carts do while they drive, and check
        that the grids keep FIELDS fields at most, and that a field asked again
        after its eviction holds the distances it held before."""
        g = grid.Grid(factory.solids())
        near = g.around([[0.0, 0.0, 0.5]])
        free = numpy.argwhere(~g.blocked)[::7][:grid.FIELDS // 2 + 10]
        goals = [(grid.X0 + (i + 0.5) * grid.CELL, grid.Y0 + (j + 0.5) * grid.CELL) for i, j in free]
        first = g.field(goals[0]).copy()
        for p in goals:
            g.field(p)
            near.field(p)
        self.assertEqual(len({g.cell(p) for p in goals}), len(goals))
        self.assertEqual(len(g.fields), grid.FIELDS)
        self.assertTrue(numpy.array_equal(g.field(goals[0]), first))

    def test_every_box_on_a_deck_stays_within_the_carts_circle(self):
        """Check that every box, turned to the cart's heading on its deck, reaches
        less far from the cart's middle than cart.CART_R, so a loaded cart keeps
        clear of the others by its own circle."""
        for path, (_, size) in factory.boxes().items():
            self.assertLess(math.hypot(size[0], size[1]) / 2, cart.CART_R, path)

    def body_clear(self, slot, rects):
        """Whether a cart's body, at every pose along the line from SLOT's approach
        into its dock, keeps clear of RECTS, rectangles as grid.footprint() gives them."""
        h = math.radians(slot.dock[2])
        u, v = numpy.meshgrid(numpy.linspace(-factory.CART_LEN / 2, factory.CART_LEN / 2, 61),
                              numpy.linspace(-factory.CART_WIDE / 2, factory.CART_WIDE / 2, 41))
        u, v = u.ravel(), v.ravel()
        for s in numpy.linspace(0.0, 1.0, 20):
            x = slot.approach[0] + (slot.dock[0] - slot.approach[0]) * s
            y = slot.approach[1] + (slot.dock[1] - slot.approach[1]) * s
            px, py = x + u * math.cos(h) - v * math.sin(h), y + u * math.sin(h) + v * math.cos(h)
            if any((grid.distance(px, py, r) == 0.0).any() for r in rects):
                return False
        return True

    def test_a_box_at_the_edge_of_a_pile_gets_a_slot_clear_of_its_neighbors(self):
        """Lay sixteen stock boxes on the aisle floor in a 4 by 4 pile, 0.6 m apart,
        and check that the box at the middle of the pile's west edge gets a slot
        whose approach is free around the pile, and that a cart's body keeps clear
        of the other boxes all the way into the dock."""
        size = factory.boxes()[factory.stock_path(0)][1]
        rects = {(i, j): grid.footprint((0.6 * i, -2.0 + 0.6 * j, 0.0), size)[0] for i in range(4) for j in range(4)}
        others = [r for k, r in rects.items() if k != (0, 1)]
        slot = GRID.slot((0.0, -1.4, 0.0), rects[0, 1], others)
        self.assertIsNotNone(slot)
        self.assertTrue(GRID.around(others).free(slot.approach), slot)
        self.assertTrue(self.body_clear(slot, others), slot)

    def test_a_box_in_the_gap_between_two_rack_rows_gets_a_slot_out_of_the_gap(self):
        """Lay a box in the 1.1 m gap between the backs of two rack rows, 2 m from
        the gap's west end, and check that it gets a slot whose approach is free,
        out past the gap's end, and that a cart's body keeps clear of the racks all
        the way into the dock."""
        size = factory.boxes()[factory.stock_path(0)][1]
        at = (-14.0, 3.7, 0.0)
        slot = GRID.slot(at, grid.footprint(at, size)[0])
        self.assertIsNotNone(slot)
        self.assertTrue(GRID.free(slot.approach), slot)
        self.assertLess(slot.approach[0], -16.0, slot)
        parts = [[(lo[0] + hi[0]) / 2, (lo[1] + hi[1]) / 2, (hi[0] - lo[0]) / 2, (hi[1] - lo[1]) / 2, 0.0]
                 for lo, hi, _ in factory.solids() if lo[2] < grid.HIGH and hi[2] > 0.02
                 and lo[0] < -12.0 and hi[1] > 2.0 and lo[1] < 5.5]
        self.assertTrue(self.body_clear(slot, parts), slot)

    def test_a_cart_docks_clear_of_a_staging_box_turned_on_the_floor(self):
        """Lay a staging box of 1.1 by 0.9 meters on the aisle floor turned by 30
        degrees, and check that it gets a slot, and that the front of a cart at
        the dock stands DOCK_GAP clear of the box's rectangle."""
        path = next(p for p in factory.boxes() if '_staging_' in p)
        at = (0.0, -2.0, 0.0)
        rect = grid.footprint(at, factory.boxes()[path][1], record.orient_z(30.0))[0]
        slot = GRID.slot(at, rect)
        self.assertIsNotNone(slot)
        h = math.radians(slot.dock[2])
        front = (slot.dock[0] + factory.CART_LEN / 2 * math.cos(h), slot.dock[1] + factory.CART_LEN / 2 * math.sin(h))
        self.assertGreater(float(grid.distance(front[0], front[1], rect)), factory.DOCK_GAP - 1e-6)
        self.assertLess(float(grid.distance(front[0], front[1], rect)), factory.DOCK_GAP + 0.1)

    def test_a_box_lies_on_the_floor_off_the_fixed_parts_below_high(self):
        """Check that no box lies on the floor at its home, and that a box in the
        aisle does at the floor, on top of another box and just below HIGH, but not
        at HIGH."""
        for path, (home, size) in factory.boxes().items():
            self.assertFalse(GRID.on_floor(grid.footprint(home, size)), path)
        for z in (0.0, 0.48, grid.HIGH - 0.01):
            self.assertTrue(GRID.on_floor(grid.footprint((-1.0, -2.0, z), (0.4, 0.3, 0.3))), z)
        self.assertFalse(GRID.on_floor(grid.footprint((-1.0, -2.0, grid.HIGH), (0.4, 0.3, 0.3))))

    def test_a_turned_box_projects_onto_its_own_rectangle(self):
        """Project a box of 0.6 by 0.2 by 0.3 meters turned by 30 degrees about z,
        and check that its footprint is the box's own rectangle at that heading,
        with its lowest corner at its bottom."""
        rect, low = grid.footprint((1.0, 2.0, 0.1), (0.6, 0.2, 0.3), record.orient_z(30.0))
        self.assertEqual(low, 0.1)
        self.assertAlmostEqual(rect[0], 1.0, 2)
        self.assertAlmostEqual(rect[1], 2.0, 2)
        self.assertEqual(sorted([round(rect[2], 2), round(rect[3], 2)]), [0.1, 0.3])
        self.assertIn(round(rect[4] % 90.0), (30, 60))

    def test_a_box_tipped_on_its_side_lies_on_the_floor_by_its_lowest_corner(self):
        """Tip a box of 0.3 by 0.4 by 0.6 meters by 90 degrees about x, so its
        bottom's middle rises to 0.2 meters and its height lies along y, and check
        that its footprint spans its height along y, that its lowest corner stands
        on the floor, and that the grid counts it on the floor although its
        translate stands above HIGH."""
        c = math.sqrt(0.5)
        at = (-1.0, -2.0, grid.HIGH + 0.05)
        rect, low = grid.footprint(at, (0.3, 0.4, 0.6), (c, c, 0.0, 0.0))
        self.assertAlmostEqual(low, at[2] - 0.2, 3)
        self.assertAlmostEqual(rect[1], at[1] - 0.3, 3)
        self.assertEqual(sorted([round(rect[2], 2), round(rect[3], 2)]), [0.15, 0.3])
        down = (at[0], at[1], 0.2)
        self.assertTrue(GRID.on_floor(grid.footprint(down, (0.3, 0.4, 0.6), (c, c, 0.0, 0.0))))

    def test_a_rectangle_blocks_the_cells_along_its_length(self):
        """Put a box of 2.4 by 0.2 meters in the aisle, and check that the distance
        to its rectangle is 0 inside it and grows from its sides, and that the grid
        around it blocks a cell near its end, which a circle of the box's half
        width leaves free."""
        rect = [-1.0, -2.0, 1.2, 0.1, 0.0]
        self.assertEqual(float(grid.distance(-1.5, -2.0, rect)), 0.0)
        self.assertAlmostEqual(float(grid.distance(-1.0, -1.6, rect)), 0.3, 6)
        self.assertAlmostEqual(float(grid.distance(0.5, -2.0, rect)), 0.3, 6)
        end = (-2.1, -2.0)
        self.assertTrue(GRID.free(end))
        self.assertFalse(GRID.around([rect]).free(end))
        self.assertTrue(GRID.around([[-1.0, -2.0, 0.1]]).free(end))

    def test_every_cart_reaches_every_slot_and_its_belt_dock(self):
        """Check that the approach of every pick slot and of each belt dock is free,
        and that a cart drives from its home to each of them."""
        for lane in range(len(factory.WRITER)):
            home = factory.home(lane)
            for slot in list(factory.PICK.values()) + list(factory.BELT_DOCK):
                self.assertTrue(GRID.free(slot.approach), slot)
                self.assertTrue(math.isfinite(GRID.field(slot.approach)[GRID.cell(home)]), (lane, slot))


class Factory(unittest.TestCase):
    def test_the_factory_composes_its_parts(self):
        """Write the warehouse to a stage, and check that it holds a component per
        part, that each cart declares the ops a cart publishes, and that each box
        also declares the orient that env publishes."""
        st = Usd.Stage.CreateInMemory()
        factory.build(st)
        comps = [p for p in st.Traverse() if Usd.ModelAPI(p).GetKind() == 'component']
        nbox = len(factory.boxes())
        self.assertEqual(len(comps), 5 + len(factory.RACK_ROW) + len(factory.TABLE_ROW) + nbox + len(factory.WRITER))
        for path in [factory.cart_path(i) for i in range(3)] + [factory.box_path(0, 0), factory.stock_path(0)]:
            order = UsdGeom.Xformable(st.GetPrimAtPath(path)).GetXformOpOrderAttr().Get()
            self.assertEqual(list(order), ['xformOp:translate', 'xformOp:orient'])


class Reset(unittest.TestCase):
    def test_a_reader_that_catches_up_keeps_what_it_read_before_a_reset_row(self):
        """Feed a cart and the dispatch a task row and then the reset row, which the
        view keeps for good, and check that each keeps the task while it catches
        up, and drops it once it caught up:
        1. Feed both the task row of cart 1, then the reset row.
        2. Check that both still know the task.
        3. Mark both as caught up, and feed the reset row again.
        4. Check that both dropped the task."""
        c = cart.Cart(Log([], 'alice'), 0, 1.5, GRID)
        d = dispatch.Dispatch(Log([], env.NAME), GRID)
        task = json.dumps({'v': json.dumps({'id': 7, 'box': factory.stock_path(0)})})
        reset = json.dumps({'v': 'max now'})
        for reader in (c.row, d.row):
            reader(c.path + '.' + record.TASK, task)
            reader(factory.FLOOR_PATH + '.' + record.RESET, reset)
        self.assertEqual(c.task['id'], 7)
        self.assertEqual(d.cart[c.path]['task']['id'], 7)
        c.started = d.started = True
        for reader in (c.row, d.row):
            reader(factory.FLOOR_PATH + '.' + record.RESET, reset)
        self.assertIsNone(c.task)
        self.assertIsNone(d.cart[c.path]['task'])


class Checkpoint(unittest.TestCase):
    def test_a_composer_restored_from_a_checkpoint_goes_on_in_step(self):
        """Restore a composer from a checkpoint taken halfway through a cart's run,
        and check that it agrees with one that applied the whole run:
        1. Give each of three carts a task, and record the edits they publish over
           60 s at 30 Hz.
        2. Apply the first half to composer A, and take its state through JSON.
        3. Apply the second half to A.
        4. Restore composer B from the state, and check that B publishes no row.
        5. Apply the second half to B, and check that A and B report the same rows."""
        with tempfile.TemporaryDirectory() as tmp:
            base = os.path.join(tmp, 'factory.usda')
            st = Usd.Stage.CreateNew(base)
            factory.build(st)
            st.Save()
            log = []
            carts = [cart.Cart(Log(log, w), i, factory.SPEED[i], GRID) for i, w in enumerate(factory.WRITER)]
            for i, c in enumerate(carts):
                task_row(c, i + 1, factory.box_path(i, 0))
            for i in range(30 * 60):
                for c in carts:
                    c.tick(1e9 + i / 30.0)
            half = len(log) // 2
            a = Recorder(base)
            a.publish(a.stage.all_rows())
            for event in log[:half]:
                a.apply(event, 'test')
            state = json.loads(json.dumps(a.state()))
            for event in log[half:]:
                a.apply(event, 'test')
            b = Recorder(base)
            b.restore(state)
            b.publish(b.stage.all_rows())
            self.assertEqual(b.out, [])
            for event in log[half:]:
                b.apply(event, 'test')
            # a key deleted before the checkpoint is gone from B and None in A
            self.assertEqual({k: v for k, v in b.stage.row.items() if v is not None},
                             {k: v for k, v in a.stage.row.items() if v is not None})

    def ckpt_run(self, tmp):
        """A factory layer under TMP, and the records of three carts' edits over 20 s,
        one record every 0.3 s of sequencing time."""
        base = os.path.join(tmp, 'factory.usda')
        st = Usd.Stage.CreateNew(base)
        factory.build(st)
        st.Save()
        log = []
        carts = [cart.Cart(RawLog(log, w), i, factory.SPEED[i], GRID) for i, w in enumerate(factory.WRITER)]
        for i, c in enumerate(carts):
            task_row(c, i + 1, factory.box_path(i, 0))
        for i in range(30 * 20):
            for c in carts:
                c.tick(1e9 + i / 30.0)
        recs = [types.SimpleNamespace(type=x2_gen.RawMsg.TYPE, data=raw, seq_time=int(n * 3e8), stream='w', seq=n)
                for n, raw in enumerate(log)]
        return base, recs

    def test_a_snapshot_asked_first_after_a_resume_holds_the_resumed_state(self):
        """Resume a composer and ask it for a snapshot before any input, and check
        that it writes the snapshot it resumed from:
        1. Apply the first 50 records to composer A, and take its snapshot.
        2. Reset composer B, and feed it A's snapshot.
        3. Ask B for a snapshot, and check that it matches A's."""
        with tempfile.TemporaryDirectory() as tmp:
            base, recs = self.ckpt_run(tmp)
            a = compose.X2Composer(SnapConn(), base, 0)
            a.conn.comp = a
            for rec in recs[:50]:
                a.on_input(rec)
            a.conn.on_snap()
            b = compose.X2Composer(SnapConn(), base, 0)
            b.conn.comp = b
            b.on_reset()
            for piece in a.conn.snap[-1]:
                b.on_state(types.SimpleNamespace(data=piece.encode()))
            b.conn.on_snap()
            self.assertEqual(b.conn.snap[-1], a.conn.snap[-1])

    def test_a_resumed_composer_takes_each_checkpoint_where_the_first_run_did(self):
        """Resume a composer from its first checkpoint, and check that it emits the
        rows and takes the checkpoints that the first run did after that point:
        1. Apply every record to composer A, which takes a checkpoint each second.
        2. Resume composer B from A's first checkpoint, and apply the records after it.
        3. Check that B emits the rows that A emitted after its first checkpoint.
        4. Check that B takes its checkpoints at A's later records, with A's snapshots."""
        with tempfile.TemporaryDirectory() as tmp:
            base, recs = self.ckpt_run(tmp)
            a = compose.X2Composer(SnapConn(), base, 1)
            a.conn.comp = a
            for rec in recs:
                a.conn.seq = rec.seq
                a.on_input(rec)
            self.assertGreater(len(a.conn.at), 2)
            first = a.conn.at[0]
            b = compose.X2Composer(SnapConn(), base, 1)
            b.conn.comp = b
            b.on_reset()
            for piece in a.conn.snap[0]:
                b.on_state(types.SimpleNamespace(data=piece.encode()))
            for rec in recs[first + 1:]:
                b.conn.seq = rec.seq
                b.on_input(rec)
            self.assertGreater(len(b.conn.rows), 0)
            self.assertEqual(b.conn.rows, a.conn.rows[a.conn.nrow[0]:])
            self.assertEqual(b.conn.at, a.conn.at[1:])
            self.assertEqual(b.conn.snap, a.conn.snap[1:])


def overlap(a, b):
    """Whether the boxes A and B, each the corners lo and hi, share a volume."""
    return all(a[0][i] < b[1][i] - 1e-6 and b[0][i] < a[1][i] - 1e-6 for i in range(3))


class Layout(unittest.TestCase):
    def test_no_two_boxes_overlap(self):
        """Check that no two movable boxes, nor a movable box and a fixed part,
        share a volume where the factory puts them."""
        boxes = [(p, ((x - w / 2, y - d / 2, z), (x + w / 2, y + d / 2, z + h)))
                 for p, ((x, y, z), (w, d, h)) in factory.boxes().items()]
        hit = [(p, q) for i, (p, a) in enumerate(boxes) for q, b in boxes[i + 1:] if overlap(a, b)]
        hit += [(p, c) for p, a in boxes for lo, hi, c in factory.solids() if overlap(a, (lo, hi))]
        self.assertEqual(hit, [])

    def test_every_slot_is_clear_of_the_fixed_parts(self):
        """Take the bounds of every box of the fixed parts, and check that none
        overlaps the box that a pick slot, an empty slot or a belt dock holds."""
        h = factory.BOX / 2
        slots = list(factory.PICK.values()) + factory.EMPTY + list(factory.BELT_DOCK)
        solids = factory.solids()
        for s in slots:
            x, y, z = s.place
            box = ((x - h, y - h, z + 0.001), (x + h, y + h, z + factory.BOX))
            hit = [comp for lo, hi, comp in solids if overlap(box, (lo, hi))]
            self.assertEqual(hit, [], 'slot at %s' % (s.place,))

    def test_the_conveyor_leaves_through_the_open_door(self):
        """Check that the conveyor runs past the north wall, and that no box of the
        walls stands in the way of a box that rides it."""
        h = factory.BOX / 2
        self.assertGreater(factory.BELT_Y[1], factory.GONE_Y)
        self.assertGreater(factory.GONE_Y, factory.FLOOR_Y[1] + 0.2 + h)
        path = ((factory.BELT_X - h, factory.BELT_Y[0], factory.BELT_TOP + 0.001),
                (factory.BELT_X + h, factory.BELT_Y[1], factory.BELT_TOP + factory.BOX))
        hit = [(lo, hi) for lo, hi, comp in factory.solids() if comp.endswith('/walls') and overlap(path, (lo, hi))]
        self.assertEqual(hit, [])


class Owner(unittest.TestCase):
    """The composer's rule on x2:owner, over the warehouse."""

    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        base = os.path.join(self.tmp.name, 'factory.usda')
        st = Usd.Stage.CreateNew(base)
        factory.build(st)
        st.Save()
        self.comp = Recorder(base)
        self.comp.publish(self.comp.stage.all_rows())
        self.rows = dict(self.comp.out)
        self.comp.out = []

    def tearDown(self):
        self.tmp.cleanup()

    def edit(self, writer, path, attr, type_name, v, sec=0.0):
        """Apply WRITER's edit of ATTR of PATH to V, of TYPE_NAME, or its delete
        when V is None, sequenced at SEC seconds, and return the keys of the rows
        it published."""
        self.comp.out = []
        value = None if v is None else record.value(type_name, v)
        event = record.make_event(writer, 0, writer, 'layout', record.make_key('%s.%s' % (path, attr), 'default'), value)
        self.comp.apply(record.parse_event(event), 'test', t=int(sec * 1e9))
        return [k for k, _ in self.comp.out]

    def test_every_box_starts_free(self):
        """Check that no box of a route or of the stock has an owner row."""
        for box in (factory.box_path(0, 0), factory.stock_path(0)):
            self.assertNotIn(box + '.' + record.OWNER, self.rows)

    def test_a_held_box_takes_edits_from_its_holder_alone(self):
        """Claim a route box as alice, then move it as bob and as alice; check that
        only alice's move lands, and that bob's is counted as refused."""
        box = factory.box_path(0, 0)
        self.edit('alice', box, record.OWNER, 'string', 'alice')
        self.assertEqual(self.edit('bob', box, 'xformOp:translate', 'double3', [1, 1, 0]), [])
        self.assertEqual(self.comp.nrefuse, 1)
        self.assertEqual(self.edit('alice', box, 'xformOp:translate', 'double3', [1, 1, 0]), [box + '.xformOp:translate'])

    def test_the_first_claim_of_a_free_box_holds_it(self):
        """Claim a stock box as max, then as ann; move it as both; release it as max,
        and claim it as ann.  Check that max's claim and move land and ann's do
        not, that the release deletes the owner row, and that ann claims it then."""
        box = factory.stock_path(0)
        own = box + '.' + record.OWNER
        self.assertEqual(self.edit('max', box, record.OWNER, 'string', 'max'), [own])
        self.assertEqual(self.edit('ann', box, record.OWNER, 'string', 'ann'), [])
        self.assertEqual(self.edit('ann', box, 'xformOp:translate', 'double3', [0, 0, 1]), [])
        self.assertEqual(self.edit('max', box, 'xformOp:translate', 'double3', [0, 0, 1]), [box + '.xformOp:translate'])
        self.assertEqual(self.edit('max', box, record.OWNER, 'string', None), [own])
        self.assertIsNone(self.comp.out[0][1])
        self.assertEqual(self.edit('ann', box, record.OWNER, 'string', 'ann'), [own])
        self.assertEqual(self.comp.nrefuse, 2)

    def test_a_claim_lapses_once_its_holder_stops_editing(self):
        """Claim a stock box as max at 0 s, and move it at 4 s.  Check that ann's
        claim is refused at 8 s, inside the lease from max's move, and holds at
        10 s; and that a checkpoint carries when max last edited it."""
        box = factory.stock_path(0)
        own = box + '.' + record.OWNER
        trans = box + '.xformOp:translate'
        self.assertEqual(self.edit('max', box, record.OWNER, 'string', 'max', 0.0), [own])
        self.assertEqual(self.edit('max', box, 'xformOp:translate', 'double3', [0, 0, 1], 4.0), [trans])
        self.assertEqual(json.loads(json.dumps(self.comp.state()))['touched'], {box: int(4e9)})
        self.assertEqual(self.edit('ann', box, record.OWNER, 'string', 'ann', 8.0), [])
        self.assertEqual(self.edit('ann', box, record.OWNER, 'string', 'ann', 10.0), [own])
        self.assertEqual(self.edit('max', box, 'xformOp:translate', 'double3', [0, 0, 2], 10.5), [])

    def test_a_repeated_claim_renews_the_lease(self):
        """Claim a stock box as max at 0 s, and claim it again as max at 4 s, as a
        cart does that holds a box standing still.  Check that the second claim
        publishes the owner row again, which env reads as the holder still holding
        it, and that ann's claim is refused at 8 s and holds at 10 s."""
        box = factory.stock_path(0)
        own = box + '.' + record.OWNER
        self.assertEqual(self.edit('max', box, record.OWNER, 'string', 'max', 0.0), [own])
        self.assertEqual(self.edit('max', box, record.OWNER, 'string', 'max', 4.0), [own])
        self.assertEqual(self.edit('ann', box, record.OWNER, 'string', 'ann', 8.0), [])
        self.assertEqual(self.edit('ann', box, record.OWNER, 'string', 'ann', 10.0), [own])

    def test_a_writer_claims_a_free_box_for_itself_alone(self):
        """Claim a stock box as ann in max's name, and check that it is refused,
        while ann may move the box, which nobody holds."""
        box = factory.stock_path(0)
        self.assertEqual(self.edit('ann', box, record.OWNER, 'string', 'max'), [])
        self.assertEqual(self.edit('ann', box, 'xformOp:translate', 'double3', [0, 0, 1]), [box + '.xformOp:translate'])


class Env(unittest.TestCase):
    """The environment's moves of the boxes nobody holds, published to a list."""

    def setUp(self):
        self.log = []
        self.f = env.Env(Log(self.log, env.NAME))

    def put(self, path, x, y, z, owner='', t=1e9):
        """Show the box at PATH at X, Y, Z, held by OWNER, as rows of the view that
        X2 sequenced at T seconds."""
        self.f.row(path + '.xformOp:translate', json.dumps({'v': [x, y, z], 'edit': 'max-1'}), False, t)
        if owner:
            self.f.row(path + '.' + record.OWNER, json.dumps({'v': owner, 'edit': 'max-1'}), False, t)

    def run_for(self, sec, t0=1e9):
        """Tick the environment at 30 Hz for SEC seconds from T0."""
        for i in range(int(sec * 30)):
            self.f.tick(t0 + i / 30.0, 1 / 30.0)

    def at(self, path):
        """Where the environment holds the box at PATH to stand, to the centimeter."""
        b = self.f.box[path]
        return [round(float(v), 2) + 0.0 for v in (b.x, b.y, b.z)]

    def tilt(self, path):
        """How many degrees the box at PATH leans or turns from upright."""
        return math.degrees(env.turned(self.f.box[path].orient, [1.0, 0.0, 0.0, 0.0]))

    def test_an_earthquake_takes_at_most_quake_max(self):
        """Set the quake to 1e300 g, and check that env shakes at QUAKE_MAX."""
        self.f.row('/factory/floor.' + record.QUAKE, json.dumps({'v': 1e300}), False)
        self.assertEqual(self.f.quake, record.QUAKE_MAX)

    def test_a_quake_row_on_another_prim_shakes_nothing(self):
        """Set x2:quake on a box rather than the floor, and check that env stays still."""
        self.f.row(factory.stock_path(0) + '.' + record.QUAKE, json.dumps({'v': 1.0}), False)
        self.assertEqual(self.f.quake, 0.0)

    def test_the_model_keeps_pace_with_the_ticks(self):
        """Tick the environment at 30 Hz for 10 s, and check that the model's time
        advanced 10 s, to within one step."""
        t0 = float(self.f.data.time)
        self.run_for(10)
        self.assertAlmostEqual(float(self.f.data.time) - t0, 10.0, delta=env.STEP)

    def test_an_earthquake_drops_shelf_boxes_until_a_reset_stops_it(self):
        """Shake the warehouse at 1.5 g for 6 s, then reset it, and check that:
        1. the shaking drops some box from a shelf onto the floor;
        2. the reset stops the shaking, so gravity pulls straight down again;
        3. a box that a row then puts on the floor stays where the row put it."""
        quake = '/factory/floor.' + record.QUAKE
        self.f.row(quake, json.dumps({'type': 'double', 'v': 1.5, 'edit': 'max-1'}), False, 1e9)
        self.run_for(6)
        shelf = [b for b in self.f.box.values() if b.home[2] > 0.3]
        self.assertTrue(any(b.z < 0.2 for b in shelf))
        self.f.started = True
        self.f.row('/factory/floor.' + record.RESET, json.dumps({'v': 'max', 'edit': 'max-2'}), False, 1e9 + 6)
        self.f.tick(1e9 + 6, 1 / 30.0)
        self.assertEqual(list(self.f.model.opt.gravity), [0.0, 0.0, -env.G])
        a = factory.stock_path(0)
        self.put(a, 0.0, -1.0, 0.0, t=1e9 + 7)
        self.run_for(1, 1e9 + 7)
        self.assertEqual(self.at(a), [0.0, -1.0, 0.0])

    def test_a_released_box_falls_to_what_is_under_it(self):
        """Release three boxes: 2 m up over the open floor, 0.3 m over a free stock
        slot, and 2 m up over a box on the floor.  Check
        that each lands upright on the floor, the slot's shelf, and the box's top,
        and that the environment then publishes nothing."""
        a, c, under, b = (factory.stock_path(k) for k in (0, 1, 2, 7))
        self.put(a, 0.0, -1.0, 2.0)
        slot = factory.STOCK[7].place
        self.put(b, slot[0], slot[1], slot[2] + 0.3)
        self.put(under, 3.0, -1.0, 0.0)
        self.put(c, 3.0, -1.0, 2.0)
        self.run_for(2)
        self.assertEqual(self.at(a), [0.0, -1.0, 0.0])
        self.assertEqual(self.at(b), [round(v, 2) for v in slot])
        self.assertEqual(self.at(c), [3.0, -1.0, factory.BOX])
        self.assertLess(max(self.tilt(p) for p in (a, b, c)), 1.0)
        n = len(self.log)
        self.run_for(1, 1e9 + 2)
        self.assertEqual(len(self.log), n)

    def test_a_box_mostly_over_an_edge_tips_off(self):
        """Put a box on the front edge of a stock slot's shelf, with 70% of it over
        the aisle.  Check that it tips over the edge and lands on its side on the
        floor."""
        p = factory.stock_path(7)
        slot = factory.STOCK[7].place
        edge = max(hi[1] for lo, hi, _ in factory.solids()
                   if lo[0] < slot[0] < hi[0] and lo[1] < slot[1] < hi[1] and abs(hi[2] - slot[2]) < 0.01)
        self.put(p, slot[0], edge + 0.2 * factory.BOX, slot[2])
        self.run_for(3)
        self.assertGreater(self.tilt(p), 45.0)
        self.assertLess(self.f.box[p].z, factory.BOX)

    def test_the_factory_rests_and_sleeps(self):
        """Tick the environment over the factory as it was built, and check that it
        publishes nothing and that every box sleeps."""
        self.run_for(1)
        self.assertEqual(self.log, [])
        self.assertEqual([b.path for b in self.f.box.values() if self.f.awake(b)], [])

    def test_a_box_pulled_from_under_another_wakes_it(self):
        """Let the factory sleep, then take the lowest box of a pallet stack away;
        check that the box on it falls onto the pallet."""
        self.run_for(0.1)
        column = {}
        for b in self.f.box.values():
            if b.path.startswith(factory.ROOT + '/box_pallet_'):
                column.setdefault((round(b.x, 2), round(b.y, 2)), []).append(b)
        low, upper = sorted(max(column.values(), key=len), key=lambda b: b.z)[:2]
        z0 = low.z
        self.put(low.path, 0.0, -1.0, 0.0)
        self.run_for(1, 1e9 + 1)
        self.assertAlmostEqual(upper.z, z0, places=2)

    def test_a_held_box_stays_where_its_holder_put_it(self):
        """Hold a box 2 m up as max, and check that the environment publishes nothing."""
        self.put(factory.stock_path(0), 0.0, -1.0, 2.0, owner='max')
        self.run_for(1)
        self.assertEqual(self.log, [])
        self.assertEqual(self.at(factory.stock_path(0)), [0.0, -1.0, 2.0])

    def test_a_box_whose_claim_lapsed_is_freed_and_falls(self):
        """Hold a box 2 m up as max, and leave it.  Check that the environment frees
        it once LAPSE_SEC passed since max's last row, and once in that second, and
        that the box falls when the view says nobody holds it."""
        box = factory.stock_path(0)
        self.put(box, 0.0, -1.0, 2.0, owner='max')
        self.run_for(env.LAPSE_SEC - 0.5)
        self.assertEqual(self.log, [])
        self.run_for(1.0, 1e9 + env.LAPSE_SEC - 0.5)
        own = record.make_key(box + '.' + record.OWNER, 'default')
        self.assertEqual([(e['key'], e['value']) for e in self.log], [(own, None)])
        self.f.row(box + '.' + record.OWNER, None, True, 1e9 + env.LAPSE_SEC)
        self.run_for(1.0, 1e9 + env.LAPSE_SEC + 1)
        self.assertEqual(self.at(box), [0.0, -1.0, 0.0])

    def test_a_box_on_the_belt_leaves_until_a_reset(self):
        """Put a box on the conveyor and another on top of it, and check that they
        leave until a reset brings them home:
        1. Run 1 s, and check that both ride north together near the belt's speed.
        2. Run 2 s, and check that both hid once past the door.
        3. Run 5 s more, and check that both stay hidden.
        4. Reset, and check that both stand upright at their homes and show."""
        a, b = factory.stock_path(0), factory.stock_path(1)
        y = factory.GONE_Y - 1.5
        self.put(a, factory.BELT_X, y, factory.BELT_TOP)
        self.put(b, factory.BELT_X, y, factory.BELT_TOP + factory.BOX)
        self.run_for(1)
        self.assertGreater(self.f.box[a].y, y + 0.5)
        self.assertAlmostEqual(self.f.box[b].y, self.f.box[a].y, places=1)
        self.run_for(2, 1e9 + 1)
        self.assertFalse(self.f.box[a].visible or self.f.box[b].visible)
        self.run_for(5, 1e9 + 3)
        self.assertFalse(self.f.box[a].visible or self.f.box[b].visible)
        self.assertNotIn(record.value('token', 'inherited'), [e['value'] for e in self.log])
        self.f.started = True
        self.f.row('/factory/floor.' + record.RESET, json.dumps({'v': 'max', 'edit': 'max-2'}), False, 1e9 + 8)
        self.run_for(1, 1e9 + 8)
        self.assertTrue(self.f.box[a].visible and self.f.box[b].visible)
        self.assertEqual([self.at(a), self.at(b)], [[round(v, 2) for v in factory.STOCK[k].place] for k in range(2)])
        self.assertLess(max(self.tilt(a), self.tilt(b)), 1.0)

    def test_a_moving_box_publishes_its_whole_turn_in_its_orient(self):
        """Drop a box turned 90 degrees about z by an orient row, and check that its
        moves go out as a translate and an orient of the same turn, and as no other
        xformOp."""
        box = factory.stock_path(0)
        self.f.row(box + '.xformOp:orient', json.dumps({'v': record.orient_z(90.0), 'edit': 'max-1'}), False, 1e9)
        self.put(box, 0.0, -1.0, 1.0)
        self.run_for(1)
        last = {e['key']: e['value']['v'] for e in self.log}
        ops = {k.split('.', 1)[1] for k in last if k.startswith(box + '.xformOp:')}
        self.assertEqual(ops, {'xformOp:translate{default}', 'xformOp:orient{default}'})
        q = last[record.make_key(box + '.xformOp:orient', 'default')]
        self.assertAlmostEqual(abs(q[0]), math.cos(math.pi / 4), places=2)
        self.assertAlmostEqual(abs(q[3]), math.sin(math.pi / 4), places=2)

    def test_the_environment_skips_its_own_rows(self):
        """Release a box, let it fall a while, and feed the environment its own
        first move back as a row; check that the box stays where the environment
        put it."""
        box = factory.stock_path(0)
        self.put(box, 0.0, -1.0, 2.0)
        self.run_for(0.3)
        z = self.f.box[box].z
        self.f.row(box + '.xformOp:translate', json.dumps({'v': [0.0, -1.0, 1.99], 'edit': 'env-0'}), True)
        self.assertEqual(self.f.box[box].z, z)


class Writer(unittest.TestCase):
    def test_a_writer_owns_only_the_edits_it_published(self):
        """Open a writer on a stream that an earlier process left at position 5,
        and publish one edit.  Check that the writer owns that edit, and that it
        disowns the earlier process's edits and another writer's edit."""
        out = writer.Writer(types.SimpleNamespace(write=lambda path, mode: AppendStream(5)),
                            '/p', '/part', 'env', 'env', made=True)
        mine = out.edit('anim', '/World/Box.visibility', 'invisible')
        self.assertEqual(mine, 'env-5')
        self.assertTrue(out.own(mine))
        self.assertFalse(out.own('env-4'))
        self.assertFalse(out.own('cart-7'))
        self.assertFalse(out.own(''))


class AppendStream:
    """A stream opened append at the end SEQ, which takes each record published."""

    def __init__(self, seq):
        self.seq = seq

    def flush(self, timeout):
        return self.seq

    def publish(self, data):
        self.seq += 1


class Pieces(unittest.TestCase):
    def test_a_snapshot_goes_in_pieces_that_join_back(self):
        """Split a snapshot too big for one record, and a small one, into pieces.  Check
        that each piece fits a record, and that the pieces join back to the snapshot."""
        big = json.dumps({'n': 1, 'pad': 'a' * 150000, 'name': 'café'})
        pieces = compose.snap_pieces(big)
        self.assertEqual(len(pieces), 3)
        self.assertTrue(all(len(p.encode()) <= compose.MAX_RECORD for p in pieces))
        self.assertEqual(json.loads(''.join(pieces))['n'], 1)
        self.assertEqual(compose.snap_pieces('{}'), ['{}'])

    def test_a_reader_takes_the_newest_whole_snapshot(self):
        """Lay out a state stream: a run's tail whose start lies before the records
        read, two whole runs, and a third a crash tore after its first piece.  Check
        that the reader takes the second whole run, its view position and its end's
        time, and that a stretch with no whole run gives none."""
        def rec(msg, t=0, data=b''):
            buf = bytearray(msg.size())
            msg.encode_into(buf)
            return types.SimpleNamespace(type=msg.TYPE, msg=bytes(buf), data=data, seq_time=t)

        def raw(text):
            return types.SimpleNamespace(type=x2_gen.RawMsg.TYPE, msg=b'', data=text.encode(), seq_time=0)

        def run(out_seq, text, t):
            return ([rec(x2_gen.SnapBegMsg(out_seq=algo_gen.SeqType(out_seq)))] + [raw(p) for p in compose.snap_pieces(text)]
                    + [rec(x2_gen.SnapEndMsg(), t)])

        a = json.dumps({'n': 1, 'pad': 'a' * 70000})
        b = json.dumps({'n': 2, 'pad': 'b' * 130000})
        recs = [raw('{"n":0}'), rec(x2_gen.SnapEndMsg(), 5)] + run(100, a, 10) + run(250, b, 20) + run(400, a, 30)[:2]
        out_seq, text, t = compose.newest_snap(recs)
        self.assertEqual((out_seq, json.loads(text)['n'], t), (250, 2, 20))
        self.assertIsNone(compose.newest_snap(recs[-2:]))

    def test_a_view_reader_exits_once_its_read_ends(self):
        """Hand take_view a read that yields a batch and then times out, and a read
        that has ended.  Check that the first gives the batch's rows with their times
        and skips a record that is no row, and that the second exits the process."""
        class Reader:
            def __init__(self, steps):
                self.steps = list(steps)

            def next_batch(self, timeout):
                step = self.steps.pop(0)
                if step == 'timeout':
                    raise compose.pyx2.Timeout('no records')
                return step

        row = types.SimpleNamespace(type=x2_gen.KeyedMsg.TYPE, msg=compose.keyed_delete('/factory/box_1.x2:owner'),
                                    data=b'', seq_time=2_000_000_000)
        raw = types.SimpleNamespace(type=x2_gen.RawMsg.TYPE, msg=b'', data=b'{}', seq_time=0)
        self.assertEqual(compose.take_view(Reader([[row, raw], 'timeout'])), [('/factory/box_1.x2:owner', None, 2.0)])
        with self.assertRaises(SystemExit):
            compose.take_view(Reader([None]))


class Log:
    """A writer named WRITER that appends each edit, as a parsed event, to LOG."""

    def __init__(self, log, writer):
        self.log = log
        self.writer = writer
        self.n = 0

    def edit(self, layer, key, value):
        self.log.append(record.parse_event(record.make_event(self.writer, self.n, self.writer, layer, key, value)))
        self.n += 1


class RawLog(Log):
    """A writer named WRITER that appends each edit, as the bytes of its record, to LOG."""

    def edit(self, layer, key, value):
        self.log.append(record.make_event(self.writer, self.n, self.writer, layer, key, value))
        self.n += 1


class SnapConn:
    """The connection of an X2Composer COMP, which takes each checkpoint at once.
    ROWS holds the view rows emitted, SNAP each snapshot's pieces, AT the SEQ that
    the test set before each checkpoint's record, and NROW how many rows came
    before each checkpoint."""

    def __init__(self):
        self.comp = None
        self.seq = None
        self.rows = []
        self.snap = []
        self.at = []
        self.nrow = []
        self.pieces = None

    def emit_keyed(self, key, text):
        self.rows.append((key, text))

    def emit_msg(self, msg):
        self.rows.append(bytes(msg))

    def publish_snap(self, piece):
        self.pieces.append(piece)

    def checkpoint(self):
        self.at.append(self.seq)
        self.nrow.append(len(self.rows))
        self.on_snap()

    def on_snap(self):
        self.pieces = []
        self.comp.on_snap()
        self.snap.append(self.pieces)


class Recorder(compose.Composer):
    """A composer whose view is a list of the (key, text) pairs it published."""

    def __init__(self, base):
        super().__init__(base)
        self.out = []

    def emit(self, key, text):
        self.out.append((key, text))


class Into:
    """A writer named WRITER that applies each edit to the composer COMP at once."""

    def __init__(self, comp, writer):
        self.comp = comp
        self.writer = writer
        self.n = 0

    def edit(self, layer, key, value):
        event = record.make_event(self.writer, self.n, self.writer, layer, key, value)
        self.comp.apply(record.parse_event(event), 'test')
        self.n += 1


class Key(unittest.TestCase):
    def test_keyed_delete_decodes(self):
        """Encode the delete of a key with colons, and check that it decodes to
        that key with the del flag set."""
        from gen import x2_gen
        import compose
        key = '/A/B.xformOp:translate{default}'
        m = x2_gen.KeyedMsg.decode(compose.keyed_delete(key))
        self.assertEqual((bytes(m.key).decode(), bool(m.flags.del_)), (key, True))

    def test_key_round_trips(self):
        """Make keys with and without an item, one inside a variant selection, and
        check that each parses back to its parts."""
        for parts in (('/A/B.xformOp:translate', 'default', None),
                      ('/A/B.xformOp:translate', 'timeSamples', '24'),
                      ('/A{color=red}B', 'references', './C.usd</C>')):
            self.assertEqual(record.parse_key(record.make_key(*parts)), parts)


if __name__ == '__main__':
    unittest.main()
