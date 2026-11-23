#!/usr/bin/env python3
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
# Source: py/samp_usdedit/export.py
#

"""Export the meshes of every component of a USD set for the browser viewer.

The viewer places each component at the world transform its view row carries,
and draws the component's meshes under it.  So the export writes, per component,
each mesh's path below the component, its transform relative to the component,
its base color and the id of its geometry.  All geometry goes into one file, so
a page loads it with one fetch: each geometry is float32 points and then uint32
triangle indices, and identical meshes share one geometry.

  export.py -base:factory.usda -out:temp/samp_usdedit/web
writes <out>/manifest.json and <out>/geom.bin.  The manifest's geoms table gives
each geometry's byte offset, point count and triangle index count.
"""

import argparse
import hashlib
import json
import os
import struct
import sys

from pxr import Usd, UsdGeom

import compose


def triangles(counts, indices):
    """The fan triangulation of a polygon mesh's face vertex COUNTS and INDICES."""
    out = []
    pos = 0
    for n in counts:
        for k in range(1, n - 1):
            out += [indices[pos], indices[pos + k], indices[pos + k + 1]]
        pos += n
    return out


def mesh_bytes(mesh):
    """The geometry of MESH, as its point count, its triangle index count, and its
    points as float32 followed by its triangles as uint32."""
    points = mesh.GetPointsAttr().Get() or []
    counts = mesh.GetFaceVertexCountsAttr().Get() or []
    indices = mesh.GetFaceVertexIndicesAttr().Get() or []
    tri = triangles(list(counts), list(indices))
    flat = [c for p in points for c in p]
    return len(points), len(tri), struct.pack('<%df' % len(flat), *flat) + struct.pack('<%dI' % len(tri), *tri)


def base_color(mesh):
    """The first displayColor of MESH, or a light grey when it has none."""
    c = UsdGeom.Gprim(mesh).GetDisplayColorAttr().Get()
    return list(c[0]) if c else [0.7, 0.7, 0.7]


def main():
    """Parse the command line, export, and return the exit code."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('-base', required=True, help='the USD set to export')
    parser.add_argument('-out', required=True, help='directory to write the manifest and geometry to')
    args = parser.parse_args([compose.x2_flag(a) for a in sys.argv[1:]])
    stage = Usd.Stage.Open(args.base)
    os.makedirs(args.out, exist_ok=True)
    cache = UsdGeom.XformCache(Usd.TimeCode.Default())
    comps = {}
    geoms = {}
    pack = open(os.path.join(args.out, 'geom.bin'), 'wb')
    for comp in stage.Traverse():
        if Usd.ModelAPI(comp).GetKind() != 'component':
            continue
        meshes = []
        for p in Usd.PrimRange(comp):
            if not p.IsA(UsdGeom.Mesh):
                continue
            npoint, ntri, data = mesh_bytes(UsdGeom.Mesh(p))
            gid = hashlib.sha1(data).hexdigest()[:16]
            if gid not in geoms:
                geoms[gid] = [pack.tell(), npoint, ntri]
                pack.write(data)
            xf, _ = cache.ComputeRelativeTransform(p, comp)
            meshes.append({'name': str(p.GetPath().MakeRelativePath(comp.GetPath())),
                           'geom': gid, 'xf': [x for row in xf for x in row],
                           'color': base_color(p)})
        comps[str(comp.GetPath())] = meshes
    pack.close()
    manifest = {'upAxis': UsdGeom.GetStageUpAxis(stage), 'components': comps, 'geoms': geoms}
    with open(os.path.join(args.out, 'manifest.json'), 'w') as f:
        json.dump(manifest, f, separators=(',', ':'))
    print('samp_usdedit.export  components:%d  geom:%d  out:%s' % (len(comps), len(geoms), args.out))
    return 0


if __name__ == '__main__':
    sys.exit(main())
