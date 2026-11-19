"""Build Field Operator geometry in the same vertex order for skins and morphs."""
import gzip
import json

import unreal as u


def build_geometry(path, glove_target=()):
    with gzip.open(path, 'rt') as stream:
        groups = json.load(stream)
    glove = groups['RebuildHide']
    for vertex, position, normal in glove_target:
        glove['vertices'][vertex] = position
        glove['normals'][vertex] = normal

    mesh = u.DynamicMesh()
    weights = []
    for slot, group in enumerate(groups.values()):
        triangles = group['triangles']
        if not triangles:
            continue
        # GeometryScript needs separate topology for the doubled binding faces.
        seen = set()
        for triangle in triangles:
            key = tuple(sorted(triangle))
            if key in seen:
                for corner, original in enumerate(triangle):
                    triangle[corner] = len(group['vertices'])
                    for attribute in ('vertices', 'normals', 'uv', 'weights'):
                        group[attribute].append(group[attribute][original])
            seen.add(key)
        buffers = u.GeometryScriptSimpleMeshBuffers(
            vertices=group['vertices'], normals=group['normals'],
            uv0=group['uv'], triangles=triangles)
        mesh.append_buffers_to_mesh(buffers, slot, True)
        weights.extend(group['weights'])

    assert mesh.get_triangle_count() == sum(len(group['triangles']) for group in groups.values())
    assert mesh.get_vertex_count() == len(weights)
    return mesh, list(groups), weights
