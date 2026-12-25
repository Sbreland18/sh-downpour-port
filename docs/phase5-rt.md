# Phase 5: ray tracing, path tracing, neural rendering and Photo Mode

2026-12-25, Windows 11, RTX 5090, clang-cl 23.1.5, Direct3D 12 unless noted. Scene for most checks: the crashed bus at the
start of `00_pe_diner`, 2560x1440. Every effect is off by default, has its own `graphics.ini` key and its own row on the Ray
Tracing page of PC Settings.

## Scene geometry

`scene_camera.cpp` hands over the camera and the lights in metres (the title's world is in centimetres). Phase 4 had the
camera's place wrong; it is the vector at view + 784. The geometry is captured from the scene's draws.

`material_shader.cpp` reads each translated pixel shader for what a ray needs: the colour texture and its tint, the texture
channel that cuts holes, and which texture coordinates belong to the material. Checked with the test views
`--rt-view normals`, `depth`, `draws`, `lights`, `cache` and `materials`, and by the test `material_shader`.

## Lights

The title bakes most of its light. What is dynamic comes from the engine's own list of the scene's lights: sky, directional,
point and spot lights with cone, radius and colour. Lights that the engine makes for a single character are left out. Each
light also says whether it touches scenery, characters or both, and traced light follows that. Without this, cutscene lights
meant only for characters lit whole rooms.

**Limit:** objects that the title gives lighting channels of their own (gameplay, cinematic) are not told apart.

## Hybrid effects

* **Shadows** (`RtShadows`, `RtSoftShadows`, `RtLightRadius`): the title draws one shadow map for each character. Its two
  shadow shaders compare nine texels; each comparison becomes a ray, stopped only by objects of the same map. The shape is the
  same as the game's, with cleaner edges.
* **Ambient occlusion** (`RtAo`) darkens the baked and the ambient light.
* **Reflections** (`RtReflections`) replace the title's cube maps. On rough or bumpy surfaces they fade back to the cube map,
  because single rays looked grainy there.
* **Global illumination** (`RtGi`) adds one bounce of the dynamic lights.

**Limit:** the film of rain water on the bus road is drawn without lighting, so it takes no ambient occlusion.

## ReSTIR GI

`RtRestir`, on when global illumination is. Path tracing always uses it. ReSTIR DI was not added: these scenes have few
dynamic lights (three at the bus).

## Path tracing

`RtPathTracing`, with 1 to 8 `RtBounces` (3 by default). It runs and looks right at the bus and in the town, prison and
monastery chapters. The change is small there, since most of the light is baked. A dark room with only the flashlight should
show the most; none has been reached in a test yet.

## Speed

Median GPU time of a frame at the bus, 2560x1440, VSync off:

| Setting | ms |
| :--- | ---: |
| No ray tracing | 1.35 |
| Reflections | 2.73 |
| Global illumination (ReSTIR, NRD) | 5.26 |
| Shadows | 6.00 |
| Ambient occlusion | 7.07 |
| Path tracing, 3 bounces | 7.6 to 7.7 |
| The same without NRD | 5.73 |
| Path tracing and ambient occlusion, DLSS Quality with Ray Reconstruction | 7.70 |
| The same without Ray Reconstruction | 7.34 |

## Denoising

NRD ReBLUR (`RtNrd`) by default. DLSS Ray Reconstruction (`RtRayReconstruction`) takes over with DLSS on; the picture was
sharp and without haze. **Limit:** a frame with no traced light, seen once in the menus, is shown without upscaling. FSR Ray
Regeneration needs a Radeon RX 9000; not tried.

## DXR 1.2

Both work and neither helps in this scene, so both stay off: shader execution reordering 8.10 ms against 7.7, opacity
micromaps 7.97. The micromap builder could settle only 158 of 94,598 alpha-tested triangles.

## Neural Radiance Cache

`RtNrc` trains every frame. This title's scene is finished in the middle of a frame, so the cache's frame is now closed at the
end of the capture (`SceneObserver::OnFrameEnd`); closing it earlier made every query fail. It costs 0.9 ms (8.53 against
7.59) with no visible change: off, and in no preset.

## Neural Texture Compression

24 of the game's textures, tinted orange, were packed with `ntc_pack` and placed in a scratch mods folder's `materials`. They
appeared in the game, decoded on the GPU and encoded again to BC7 (39.6 to 50.3 dB against the decode). A 1024x1024 texture
is a 500 KB file for 1024 KB of texels, and takes about 8 ms to decode when it loads.

## Material overrides

Replacement textures work, as above. Material files too: with `Emissive` set on 24 textures, rocks, bus and trees
were lit orange by their surroundings. A glowing surface lights what is around it; it does not look brighter itself.

**Limit:** the hair of the player's character mixes its dark colour from several shader constants, which the material reader
does not follow; in strong traced light it takes too much.

## Cross-Vendor Neural Rendering and DLSS 5

The SM 6.10 linear algebra test layer compiles, but this driver offers shader model 6.9 and no linear algebra. PC Settings
says so in its row. The DLSS 5 slot holds no files, nothing is wired to it, and its row says that too.

## Photo Mode

F9, or Back and right stick click. `photo_view.cpp` answers the engine's two questions for the player's camera (place and
angles, field of view) with the free camera's. The clocks and sound stop, and the engine is told that the game is paused:
its shortest frame is 0.5 ms, so with the clocks stopped alone Murphy still swayed slowly.

Checked with scripted input: moving, turning, zoom, depth of field, HUD hidden and shown, reset, leaving with F9 and with the
gamepad, and with ray tracing on. On-screen tips are drawn into a texture first and blended over the finished picture; such
blended draws now count as HUD, also in the picture without HUD that frame generation is given.

## PC Settings

Checked from the pause menu: shadows, ambient occlusion, reflections, global illumination and path tracing, each switched on
while the game ran. From the main menu: shadows switched off. Rows that cannot be used are grey and say why. The sun shadow
strength row of the earlier ports did nothing here and is gone.

`--simulate-gpu` with the Auto preset: RTX 5090 Ultra (path tracing), RTX 3080 Ti, RX 9070 and Arc B580 High with DLSS, FSR and
XeSS, GTX 1060 Medium without ray tracing, Steam Deck its own preset.

## Other checks

* **Raster only:** a run with everything off logs no BLAS, TLAS, ReSTIR, NRD or NRC work. After switching the effects off while
  playing, the log says "all effects off; raster only" and no more ray tracing work follows.
* **Vulkan:** the hybrid effects, global illumination and path tracing run and match Direct3D 12 by eye.
* **`--gpu-validation`** with path tracing, shadows, ambient occlusion and reflections: Direct3D 12 reports only the known IDs
  820 and 989, Vulkan only unused vertex attributes.
* **Frame generation** with path tracing on a 175 Hz screen: DLSS 4x 43.7 to 175 fps, FSR 87.5 to 175, XeSS 84.2 to 168.3.
