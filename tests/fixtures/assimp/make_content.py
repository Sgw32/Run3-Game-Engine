"""Create isolated, authored import/render fixtures; never modifies game content."""
import argparse
import base64
import json
from pathlib import Path
import shutil
import struct
import zlib


def png(pixels):
    def chunk(kind, data):
        return struct.pack('>I', len(data)) + kind + data + struct.pack('>I', zlib.crc32(kind + data))
    raw = b''.join(b'\0' + bytes(pixels[y * 8:y * 8 + 8]) for y in range(2))
    return (b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', 2, 2, 8, 6, 0, 0, 0))
            + chunk(b'IDAT', zlib.compress(raw)) + chunk(b'IEND', b''))


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('output', type=Path)
    args = parser.parse_args()
    root = args.output.resolve()
    repo = Path(__file__).resolve().parents[3]
    models = root / 'run3/models'
    scene = root / 'run3/maps/high/assimp_smoke'
    scene.mkdir(parents=True, exist_ok=True)
    (models / 'textures').mkdir(parents=True, exist_ok=True)
    colour = png([220, 60, 20, 255, 30, 180, 80, 0, 30, 100, 220, 255, 240, 200, 60, 255])
    normal = png([128, 128, 255, 255] * 4)
    mr = png([255, 180, 90, 255] * 4)
    (models / 'textures/checker.png').write_bytes(colour)
    for name in ('triangle.obj', 'triangle.mtl'):
        shutil.copyfile(Path(__file__).parent / 'models' / name, models / name)
    shutil.copyfile(repo / 'assimp/test/models/FBX/box.fbx', models / 'box.fbx')
    chunks = [struct.pack('<9f', -0.5, 0, 0, 0.5, 0, 0, 0, 1, 0),
              struct.pack('<9f', *([0, 0, 1] * 3)), struct.pack('<6f', 0, 0, 1, 0, 0.5, 1),
              struct.pack('<6f', 0.1, 0.1, 0.9, 0.1, 0.5, 0.9), struct.pack('<3H', 0, 1, 2)]
    views, buffer = [], b''
    for chunk in chunks:
        views.append(dict(buffer=0, byteOffset=len(buffer), byteLength=len(chunk)))
        buffer += chunk
    accessors = [dict(bufferView=0, componentType=5126, count=3, type='VEC3', min=[-0.5, 0, 0], max=[0.5, 1, 0]),
                 dict(bufferView=1, componentType=5126, count=3, type='VEC3'),
                 dict(bufferView=2, componentType=5126, count=3, type='VEC2'),
                 dict(bufferView=3, componentType=5126, count=3, type='VEC2'),
                 dict(bufferView=4, componentType=5123, count=3, type='SCALAR')]
    material = dict(name='SharedName', doubleSided=True,
                    pbrMetallicRoughness=dict(baseColorTexture=dict(index=0), metallicFactor=0.6,
                                              roughnessFactor=0.8, metallicRoughnessTexture=dict(index=2)),
                    normalTexture=dict(index=1), occlusionTexture=dict(index=2),
                    emissiveTexture=dict(index=0), emissiveFactor=[0.1, 0.2, 0.3])
    mask = dict(name='Mask', doubleSided=True, alphaMode='MASK', alphaCutoff=0.5,
                pbrMetallicRoughness=dict(baseColorTexture=dict(index=0), metallicFactor=0))
    unlit = dict(name='Unlit', doubleSided=True, extensions={'KHR_materials_unlit': {}},
                 pbrMetallicRoughness=dict(baseColorTexture=dict(index=0)))
    model = dict(asset=dict(version='2.0'), scene=0, scenes=[dict(nodes=[0, 1, 2])],
                 nodes=[dict(name='Surface', mesh=0, translation=[-1.2, 0, 0]),
                        dict(name='Surface', mesh=1), dict(name='Surface', mesh=2, translation=[1.2, 0, 0])],
                 meshes=[dict(primitives=[dict(attributes=dict(POSITION=0, NORMAL=1, TEXCOORD_0=2, TEXCOORD_1=3),
                                               indices=4, material=i)]) for i in range(3)],
                 materials=[material, mask, unlit], textures=[dict(source=i) for i in range(3)],
                 images=[dict(uri='data:image/png;base64,' + base64.b64encode(image).decode()) for image in (colour, normal, mr)],
                 buffers=[dict(byteLength=len(buffer), uri='data:application/octet-stream;base64,' + base64.b64encode(buffer).decode())],
                 bufferViews=views, accessors=accessors, extensionsUsed=['KHR_materials_unlit'])
    (models / 'surfaces.gltf').write_text(json.dumps(model), encoding='utf-8')
    (root / 'resources_high_high.cfg').write_text('FileSystem=run3/models\n', encoding='utf-8')
    (scene / 'scene.cfg').write_text('Scene=scene.xml\nSequence=sequence.xml\n', encoding='utf-8')
    (scene / 'sequence.xml').write_text('<sequence><adents/><events/></sequence>', encoding='utf-8')
    (scene / 'scene.xml').write_text('''<scene>
  <environment><player x="0" y="0" z="300"/><colourAmbient r="0.2" g="0.2" b="0.2"/></environment>
  <nodes>
    <node name="ground"><position x="0" y="-10" z="0"/><scale x="400" y="1" z="400"/>
      <entity name="ground" meshFile="run3/models/box.fbx"/></node>
    <node name="fbx"><position x="-120" y="40" z="0"/><scale x="0.1" y="0.1" z="0.1"/>
      <entity name="fbx" meshFile="run3/models/box.fbx"/></node>
    <node name="gltf"><position x="0" y="0" z="0"/><scale x="60" y="60" z="60"/>
      <entity name="gltf" meshFile="run3/models/surfaces.gltf"/></node>
    <node name="obj"><position x="130" y="0" z="0"/>
      <entity name="obj" meshFile="run3/models/triangle.obj"/></node>
    <node name="sun"><light name="sun" type="directional" castShadows="true">
      <direction x="0" y="-1" z="-1"/><colourDiffuse r="0.8" g="0.8" b="0.8"/></light></node>
  </nodes>
</scene>''', encoding='utf-8')
    print(root)


if __name__ == '__main__':
    main()
