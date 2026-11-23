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
# Source: py/samp_usdedit/record.py
#

"""The edit record of the collaborative USD demo: the event a writer publishes, and
the key and value of the field an event sets.

An event is JSON naming its writer, the writer's count N, its author, a shared
layer, a key and a value; a value of null clears the field.  A key
names one field of one spec in a layer, as `<spec path>{<field>}`, and a list-op
item or a time sample appends `[<item>]`.  A value is JSON holding the USD value
type and the value.  txt/x2/samp_usdedit.md states the rules.
"""

import json
import math
import re

# The (class, narrow, narrows) of each USD value type an edit named, filled by _usd_type.
_TYPE = {}

# The field of a key that names a whole prim spec, so that deleting it removes
# the prim from the layer.
SPEC = '__spec__'
# The attribute of a component that names the writer holding it, which alone may
# edit the component; a component that names none is free to every writer.
OWNER = 'x2:owner'
# The attributes of a cart, each a string of JSON: the task that env.py gives it,
# {"id": n, "box": path}, and the run by which the cart carries the task out,
# {"task": n, "box": path, "t0": seconds, "from": [x, y, heading]} while it runs
# and {"task": n} once it ended.
TASK = 'x2:task'
RUN = 'x2:run'
# The attribute of a component whose edit resets the stage to its start: the
# composer clears every shared layer and then sets the attribute, so its row tells
# each reader of the view where the reset stands in the log.
RESET = 'x2:reset'
# The attribute of a component whose double value shakes the warehouse: the peak
# acceleration of the ground in g while above 0, and no earthquake at 0 or unset.
QUAKE = 'x2:quake'
# The strongest earthquake a reader takes, in g; quake.py and the page ask for less.
QUAKE_MAX = 2.0
# The farthest from the origin, in meters, that a reader takes a place from a view
# row; the warehouse spans a few tens of meters.
REACH = 1000.0
# The seconds a claim lasts after the holder's last edit of the component, by the
# time X2 sequenced the edits; a holder that edits it again renews the claim.
LEASE_SEC = 5.0
# The most bytes an event may take.  A cart's run lists every box on the floor, a few
# KB after an earthquake, and the rows an event moves stay inside one view record.
MAX_EVENT = 32768


def make_key(path, field, item=None):
    """The key of FIELD of the spec at PATH, with ITEM for a list-op item or a
    time sample."""
    key = '%s{%s}' % (path, field)
    if item is not None:
        key += '[%s]' % item
    return key


def parse_key(key):
    """The (path, field, item) a key names; ITEM is None for a plain field.  The
    key is parsed from the right, since a variant selection puts braces in a
    path."""
    item = None
    rest = key
    j = key.rfind('}[')
    if key.endswith(']') and j >= 0:
        item = key[j + 2:-1]
        rest = key[:j + 1]
    i = rest.rfind('{')
    if not rest.endswith('}') or i < 0:
        raise ValueError('not an edit key: %r' % key)
    return rest[:i], rest[i + 1:-1], item


def value(type_name, v, **extra):
    """The value of USD type TYPE_NAME holding V, as the dict an edit event carries.
    EXTRA adds members, such as the specifier and typeName of a spec record."""
    out = {'type': type_name, 'v': v}
    out.update(extra)
    return out


def parse_dict(text):
    """The dict that TEXT, a string of JSON such as an x2:task's value, holds, or
    None when it holds none."""
    try:
        v = json.loads(text)
    except (TypeError, ValueError):
        return None
    return v if isinstance(v, dict) else None


def make_value(type_name, v, **extra):
    """The JSON text of value(TYPE_NAME, V, **EXTRA)."""
    return json.dumps(value(type_name, v, **extra), separators=(',', ':'))


def parse_value(data):
    """The dict a value's JSON text holds."""
    return json.loads(data)


def _usd_type(type_name):
    """The (class, narrow, narrows) of the USD value type TYPE_NAME: the Gf or Vt
    class that holds a list of it, the array class that narrows a scalar float or
    half, and whether the type stores its numbers below double precision, where a
    finite double may round to inf.  The answer is kept per type name."""
    if type_name not in _TYPE:
        from pxr import Sdf, Vt
        tn = Sdf.ValueTypeNames.Find(type_name)
        _TYPE[type_name] = (tn.type.pythonClass if tn else None,
                            {'float': Vt.FloatArray, 'half': Vt.HalfArray}.get(type_name),
                            bool(tn) and re.fullmatch(r'float|.*half|Gf\w*[fh]', tn.scalarType.cppTypeName) is not None)
    return _TYPE[type_name]


def narrows(type_name):
    """Whether the USD value type TYPE_NAME may round a finite JSON number to inf."""
    return _usd_type(type_name)[2]


def to_usd(value):
    """The USD value of VALUE, a parsed record value, at the precision its type
    stores.  A vector, matrix or array type builds its Gf or Vt class from the JSON
    list, a quaternion from its real part and then its imaginary ones, a float or
    half narrows to that type, and any other scalar passes as it is."""
    v = value.get('v')
    type_name = value.get('type', '')
    if type_name:
        cls, narrow, _ = _usd_type(type_name)
        if cls is not None and isinstance(v, list) and type_name.startswith('quat'):
            v = cls(*v)
        elif cls is not None and isinstance(v, list):
            v = cls(v)
        elif narrow is not None and isinstance(v, (int, float)) and not isinstance(v, bool):
            v = narrow([v])[0]
    return v


def orient_z(deg):
    """The orient of a part turned DEG degrees about z, as every writer publishes
    it: a quaternion with its real part first and not negative, to 4 places."""
    h = math.radians((deg + 180.0) % 360.0 - 180.0) / 2
    return [round(math.cos(h), 4), 0.0, 0.0, round(math.sin(h), 4)]


def heading_of(orient):
    """The heading in degrees of ORIENT, a quaternion with its real part first:
    the angle about z from the x axis to where the turn takes it."""
    w, x, y, z = orient
    return math.degrees(math.atan2(2 * (w * z + x * y), 1 - 2 * (y * y + z * z)))


def num(x, lim=math.inf):
    """Whether X is a number, and no bool, of magnitude below LIM.  It compares
    without converting, so an integer too large for a float is refused."""
    return isinstance(x, (int, float)) and not isinstance(x, bool) and -lim < x < lim


def point(v, n):
    """V as a tuple when it is a list of N numbers each within REACH, else None."""
    ok = isinstance(v, list) and len(v) == n and all(num(e, REACH) for e in v)
    return tuple(float(e) for e in v) if ok else None


def orient(v):
    """V, a quaternion with its real part first, scaled to length 1 as a list,
    or None when it is no list of four numbers or too short to scale."""
    if not (isinstance(v, list) and len(v) == 4 and all(num(e, 1e6) for e in v)):
        return None
    norm = math.sqrt(sum(float(e) * float(e) for e in v))
    return [float(e) / norm for e in v] if norm > 1e-6 else None


def make_event(writer, n, author, layer, key, value):
    """The JSON text of edit N of WRITER by AUTHOR: VALUE, the parsed value or None
    for a delete, under KEY in LAYER."""
    return json.dumps({'writer': writer, 'n': n, 'author': author, 'layer': layer, 'key': key,
                       'value': value}, separators=(',', ':'))


def finite(data):
    """Whether every number in DATA, JSON data, is finite."""
    if isinstance(data, float):
        return math.isfinite(data)
    if isinstance(data, (list, tuple)):
        return all(finite(x) for x in data)
    return True


def _refuse(text):
    """Refuse the JSON constant TEXT, NaN or Infinity, which a browser's JSON.parse
    takes nowhere in the view."""
    raise ValueError('not a finite number: ' + text)


def parse_event(data):
    """The dict of the event that DATA, bytes or text, holds, or None when DATA is
    no event of this demo, as another stream's record in the partition is.  Any
    writer can put any record there, so a record over MAX_EVENT bytes, one the
    parser raises on, or one whose value holds a number that is not finite, is
    skipped."""
    try:
        event = json.loads(data, parse_constant=_refuse) if len(data) <= MAX_EVENT else None
    except Exception:
        return None
    ok = isinstance(event, dict) and isinstance(event.get('writer'), str) and isinstance(event.get('n'), int)
    value = event.get('value') if ok else None
    return event if ok and 'key' in event and (not isinstance(value, dict) or finite(value.get('v'))) else None


def edit_id(event):
    """The edit id of EVENT, <writer>-<n>, which the view rows it moves carry back."""
    return '%s-%d' % (event['writer'], event['n'])
