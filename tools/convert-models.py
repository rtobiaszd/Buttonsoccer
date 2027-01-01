#!/usr/bin/env python3
"""Converte GLB (glTF binario, 1 malha texturizada) para o formato leve
'.mesh' lido por render.hpp nos jogos VR.

Formato .mesh (little-endian):
  char[4] magic "FBVM"; u32 versao=1; u32 nVertices; u32 nIndices;
  u32 texW; u32 texH; depois vertices interleaved (pos3 normal3 uv2,
  float32), indices u32 e textura RGB565 (texW*texH*2 bytes).
Origem normalizada: centro XZ em 0 e base (min Y) em 0.
Uso: convert-models.py entrada.glb saida.mesh [texSize]
Requer: numpy, Pillow. Modelos CC0 ver CREDITS.md de cada projeto.
"""
import io, json, struct, sys
import numpy as np
from PIL import Image

def load_glb(fn):
    d = open(fn, 'rb').read()
    assert d[:4] == b'glTF', 'nao e GLB'
    ln = struct.unpack('<I', d[12:16])[0]
    j = json.loads(d[20:20 + ln])
    off = 20 + ln
    bln = struct.unpack('<I', d[off:off + 4])[0]
    buf = d[off + 8:off + 8 + bln]
    def acc(i):
        a = j['accessors'][i]; bv = j['bufferViews'][a['bufferView']]
        dt = {5126: 'f4', 5123: 'u2', 5125: 'u4', 5121: 'u1'}[a['componentType']]
        n = {'SCALAR': 1, 'VEC2': 2, 'VEC3': 3, 'VEC4': 4}[a['type']]
        arr = np.frombuffer(buf, dtype=dt, count=a['count'] * n,
                            offset=bv.get('byteOffset', 0) + a.get('byteOffset', 0))
        return arr.reshape(-1, n) if n > 1 else arr
    pos, nor, uv, idx = [], [], [], []
    base = 0
    for mesh in j['meshes']:
        for prim in mesh['primitives']:
            p = acc(prim['attributes']['POSITION']).astype(np.float64)
            pos.append(p)
            nor.append(acc(prim['attributes']['NORMAL']).astype(np.float64))
            uv.append(acc(prim['attributes']['TEXCOORD_0']).astype(np.float64))
            idx.append(acc(prim['indices']).astype(np.int64).reshape(-1, 3) + base)
            base += len(p)
    pos = np.vstack(pos); nor = np.vstack(nor); uv = np.vstack(uv)
    idx = np.vstack(idx)
    img = None
    if j.get('images'):
        im = j['images'][0]; bv = j['bufferViews'][im['bufferView']]
        raw = buf[bv.get('byteOffset', 0):bv.get('byteOffset', 0) + bv['byteLength']]
        img = Image.open(io.BytesIO(raw)).convert('RGB')
    return pos, nor, uv, idx, img

def convert(src, dst, tex_size=512):
    pos, nor, uv, idx, img = load_glb(src)
    lo, hi = pos.min(0), pos.max(0)
    pos[:, 0] -= (lo[0] + hi[0]) / 2
    pos[:, 2] -= (lo[2] + hi[2]) / 2
    pos[:, 1] -= lo[1]
    nl = np.linalg.norm(nor, axis=1, keepdims=True)
    nor = nor / np.maximum(nl, 1e-9)
    verts = np.hstack([pos, nor, uv]).astype('<f4')
    if img is None:
        img = Image.new('RGB', (4, 4), (200, 200, 200))
    img = img.resize((tex_size, tex_size), Image.LANCZOS)
    px = np.asarray(img).astype(np.uint16)
    rgb565 = ((px[:, :, 0] >> 3) << 11) | ((px[:, :, 1] >> 2) << 5) | (px[:, :, 2] >> 3)
    with open(dst, 'wb') as f:
        f.write(b'FBVM')
        f.write(struct.pack('<5I', 1, len(verts), idx.size, tex_size, tex_size))
        f.write(verts.tobytes())
        f.write(idx.astype('<u4').tobytes())
        f.write(rgb565.astype('<u2').tobytes())
    print(f"{dst}: {len(idx)} tris, bounds {(hi-lo).round(3)}")

if __name__ == '__main__':
    convert(sys.argv[1], sys.argv[2], int(sys.argv[3]) if len(sys.argv) > 3 else 512)
