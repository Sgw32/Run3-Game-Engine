# Importing models at runtime

Run3 builds the repository's `assimp` checkout (currently 6.0.6) and the
modernized `ogre-assimp` bridge. Neither a system Assimp nor an older version is
substituted. Initialize both submodules when preparing a fresh checkout:

```powershell
git submodule update --init assimp ogre-assimp
cmake --build --preset windows-msvc-x64-release --target run3_shell run3_assimp_tests
ctest --preset windows-msvc-x64-release -R run3_assimp --output-on-failure
cmake --install build/windows-msvc-x64-release --prefix build/install/windows-release
```

The Assimp checkout's enabled importers determine available formats. FBX, OBJ,
glTF/GLB, Collada, 3DS, PLY, STL and other default Assimp importers are built.
Experimental importers such as USD are not enabled automatically. `.mesh` files
continue through Ogre's native loader.

## DotScene

Use the existing `meshFile` attribute with the source format:

```xml
<node name="imported_crate">
    <position x="100" y="0" z="-300" />
    <rotation qw="1" qx="0" qy="0" qz="0" />
    <scale x="1" y="1" z="1" />
    <entity name="imported_crate" meshFile="run3/models/crate/crate.fbx" />
</node>
```

Put the model below the content root. Full content-relative paths work without
adding its directory to `resources_*.cfg`; a bare filename also works when its
directory is an Ogre resource location. Keep external textures, OBJ `.mtl`
files and other sidecars at their authored relative paths beside the model.
Embedded FBX/glTF textures are loaded into memory; source assets are not rewritten.
Resources inside Ogre archives can be imported through the resource-stream path.

Omit `materialFile` to use the imported material assignments. `materialFile`
still supplies an explicit Run3 material override. XML `<subentity>` overrides
still require the scene's `processSubmeshes="true"`; that setting does not
disable the model's own embedded material assignments.

The same model loading path is used for sequence-created entities and visual
parts, including doors, trains, computers and NPCs. Existing NPC animation/bone
configuration must use names actually present in the imported skeleton.

## Materials and lighting

Imported materials are converted through `OgreLighting::configureMaterial` for
the selected `legacy-forward`, `fast-forward`, `pbr` or `deferred` pipeline.
The importer preserves base color/opacity, specular color and shininess,
emissive color, double-sidedness and glTF unlit/alpha modes. It loads external
or embedded base-color, normal, specular, AO and emissive maps. Separate opacity
textures are packed into base-color alpha. Metallic and roughness textures are
packed as G=roughness, B=metallic, with their scalar factors applied. Color maps
use sRGB in linear-light pipelines; normal and material-data maps remain linear.

Mesh, material, skeleton and texture names are scoped to the source model and
map. Two files using a material named `Material` do not overwrite one another.
Repeated instances share the converted model within a map; unloading the map
releases the imported resources and generated shaders. There is no disk cache.

Node transforms and UV channels are retained. Node instances with duplicate
names remain distinct, and mirrored transforms correct triangle winding.
Untextured geometry receives a zero-filled UV0 so Ogre's PBR stage can render
constant-color materials. Tangents are generated when possible; absent tangent
bases fall back to ordinary normals. Model coordinates are used as returned by
Assimp: the importer does not impose a further meters-to-centimeters scale.
Run3 world units are centimeters; use the DotScene scale to size assets.

Current material sampling uses UV0; additional UV channels are preserved in the
mesh but an imported texture requesting another channel produces a warning.
Custom DCC shader graphs, procedural textures, displacement, cameras and lights
inside model files are not translated. Use DotScene lights/cameras. Missing or
unsupported images produce a logged constant-material fallback. Morph-target
animation is not converted; skeletal animation is supported, with DCC-specific
animation behaviors requiring asset-specific verification.

## Reproducible checks

CPU tests exercise FBX geometry and skeletons, repeated imports, mirrored and
unnamed nodes, OBJ sidecars through Ogre resource streams, embedded glTF images,
UV1 preservation, and material conversion. They use the attached Assimp test data
in place, without redistributing it into game content.

Generate isolated renderer-test content with:

```powershell
python tests/fixtures/assimp/make_content.py build/verification/assimp-content
```

Run `run3_shell` with that directory as `--content-root`, `--map assimp_smoke`,
`--scene-quality high`, `--texture-quality high`, and a separate `--user-dir`.
The fixture includes FBX, OBJ with an external PNG, and glTF with embedded
textures, normal/MR/AO/emissive inputs, cutout alpha and an unlit material.
Renderer checks must inspect logs for skipped sections and shader failures;
successful Assimp parsing alone does not prove rendering.

Verified on Windows/D3D11: the generated fixture completed in all four pipelines
with high shadows. Deferred and PBR also completed a repeated map load. The
deferred check additionally caught and fixed stale pre-map shadow layouts in
the G-buffer scheme. GL3+ and an arbitrary production asset collection have not
been visually acceptance-tested.

Changes to `ogre-assimp` live inside its submodule. Preserve/commit those changes
in that repository and update the parent gitlink when publishing the integration;
a parent gitlink alone cannot contain uncommitted submodule modifications.
