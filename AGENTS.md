# AGENTS.md — Non-Negotiable Guardrails & Engineering Contracts

## 1. Strict Spoiler Firewall (CRITICAL — ZERO TERMINAL LEAKS)
- User has NOT played the *Ocarina of Time* Switch 2 remake.
- NEVER run `ls`, `find`, `cat`, `strings`, print, log, or include arbitrary `.nup` internal paths/filenames in stdout, stderr, error messages, or chat replies.
- NEVER print `.hidden_source_map.json`.
- NEVER mention *Ocarina of Time* story, bosses, dungeons, NPCs, or late-game locations.
- Stream the `.nup` TOC locally in Python (`lunixxx37/NupExplorer` `nupx/` or `ItsNotRexed/Hookshot` `nx2/nup.py`) using a **silent allowlist + hard denylist**, immediately renaming outputs to blind IDs (`ROCK_001.glb`, `TREE_001.glb`, `FOLIAGE_001.glb`, etc.).
- Print ONLY anonymized category counts (e.g., `rocks=14, trees=9`).
- NEVER upload the 23.86 GiB `.nup` to Kaggle.

## 2. Clean Extraction Only (NO `.cap` Captures)
- Do NOT use BananaNative `.cap` captures for models or materials.
- Extract clean rest-pose `.bfres.zs` + raw PBR `.bntx.zs` (`_Alb`, LA-packed `_Nrm` where Red=X & Alpha=Y -> reconstruct Z, `_Rgh`, `_Mtl`, `_AO`) directly from the `.nup`.

## 3. Termux Environment Split & Tooling Rules
- Keep `git`, `gh`, `rish`, `kaggle`, and `termux-wake-lock` in **native Termux**.
- If binary Python dependencies (`zstandard`, `texture2ddecoder`, `ktx` CLI) fail to build on Termux Bionic libc, install/use `proot-distro` (glibc) instead of fighting Bionic compiler errors.
- **Shizuku `rish` APK Install:** `rish` runs as `shell` (UID 2000) and cannot read Termux's `~/`. Always copy APKs to `/sdcard/Download/` first OR stream via:
  ```bash
  rish -c "pm install -r -d -S $(stat -c%s app.apk)" < app.apk
  ```
- **Termux Vision Verification:** Never hallucinate seeing an image. Before Phase 1A, run a 1-image test checking whether Termux `agy` reads local PNG/JPG files via `@path`; if not, wire a small Python `google-genai` vision-audit helper reading `audit_sheet_iterN.png` + `references/` and returning structured JSON defects.

## 4. Two-Tier Hotfix Architecture (`/sdcard/Download/mm_overhaul/`)
- `Android/app/src/main/AndroidManifest.xml` already declares `android.permission.MANAGE_EXTERNAL_STORAGE`. Grant once after install via:
  ```bash
  rish -c "appops set $APP_ID MANAGE_EXTERNAL_STORAGE allow"
  ```
- **Tier 1 (Native Renderer Plugin Hotfix):** `/sdcard/Download/mm_overhaul/hotfix/libmm_overhaul.so`
  - Keep `2Ship` host changes minimal (~200–300 lines) exposing a versioned **100% plain-C ABI** (`OverhaulHostAPI` / `OverhaulPluginAPI`).
  - **NO C++ STL types** and **NO `ImGuiContext*`** across the `.so` boundary. The host draws the tiny ImGui hot-reload/profiler panel from plain-C `OverhaulConfig` and `OverhaulStats` structs exposed by the plugin.
  - Put `cgltf`, `libktx`, HDR FBOs, PBR, shadows, GTAO, planar water, sky, volumetrics, particles, and skinning UBOs inside `libmm_overhaul.so`.
  - Dedicated fast CI workflow (`build-overhaul-hotfix-so.yml`) rebuilds ONLY `libmm_overhaul.so` in < 1 min.
  - **Android 16 Safe Staging Loader:** Never `dlopen()` from `/sdcard/` (`noexec`). On boot, if `/sdcard/Download/mm_overhaul/hotfix/libmm_overhaul.so` is newer (size/mtime/hash), copy to private `code_cache/libmm_overhaul.so`, apply **`chmod 0444` (read-only)** before `dlopen()`, and protect with a `hotfix_booting.lock` crash-guard sentinel (if previous launch crashed before first frame, skip hotfix and boot vanilla safely).
  - **SELinux Fallback:** If `dlopen()` from `code_cache` is blocked by Android 16 SELinux, toggle CMake `-DOVERHAUL_STATIC_PLUGIN=ON` to link the exact same C-ABI plugin statically without re-architecting, keeping Tier 2 100% hotfixable.
- **Tier 2 (Zero-Rebuild Data, Art Direction & Shader Hotfixes):**
  - `references/` — cropped 2026 style reference screenshots (user-supplied before Phase 1A)
  - `shaders/*.glsl` — live host ImGui hot-reload button calling plugin `ReloadShaders()`, no restart
  - `config/` — `overhaul_manifest.json`, `art_bible.json`, `bone_map_*.json`, `luts/*.cube`
  - `zones/<scene_hex>/` — `room_overhaul.glb`, `room_instances.bin`, `room_col_delta.bin`, `lights.json`, `textures/*.ktx2`
  - `heroes/` — `HERO_YOUNG_LINK.glb`, `HERO_SKULL_KID.glb`, `textures/*.ktx2`

## 5. Single Coordinate Contract (LOCKED)
Shared identically by `room_overhaul.glb`, `room_instances.bin`, and `room_col_delta.bin`:
- Scale: **1.0 Blender meter = 10.0 N64 units** (`MM_UNITS_PER_METER = 10.0`, `METERS_PER_MM_UNIT = 0.1`, adjust only if a scene audit proves otherwise, and update everywhere atomically).
- Axes (Blender Z-up right-handed -> Majora's Mask / N64 Y-up right-handed):
  - `mm_x =  blender_x * 10.0`
  - `mm_y =  blender_z * 10.0`
  - `mm_z = -blender_y * 10.0`
- Inverse (Majora's Mask Y-up -> Blender Z-up):
  - `blender_x =  mm_x * 0.1`
  - `blender_y = -mm_z * 0.1`
  - `blender_z =  mm_y * 0.1`
- Determinant is `+1` (pure `-90°` rotation around X, preserves outward-facing CCW triangle winding!).

## 6. Collision Integrity (ZERO Clip-Ins for Link or Camera)
- Keep vanilla static collision (`COL_VANILLA_LOCKED`) intact for unchanged floors/stairs/doors; snap replacement floors within `<= 2.0 cm` (`<= 0.2` N64 units).
- For newly added solid models (tree trunks, rocks, rock clusters, cliffs, ruins, house walls, bridge rails, fences), export watertight low-poly hulls into `room_col_delta.bin`.
- **Pre-`BgCheck_Allocate()` Injection (CRITICAL):** Strictly BEFORE `BgCheck_Allocate()` builds `StaticLookup` in `mm/src/code/z_bgcheck.c`, clone `CollisionHeader`, append `Vec3s` vertices + `CollisionPoly` triangles (computing valid N64 `0x7FFF` fixed-point unit normals and `dist` plane offsets) + `SurfaceType` entries, and expand `minBounds`/`maxBounds` (`Vec3s`) to enclose all new vertices.
- Enforce strictly **outward-facing winding normals** (no one-way trapping inside rocks).
- Enable **camera-collision blocking flags** on solid cliffs/walls/trunks.
- Assign valid N64 `SurfaceType` IDs (stone/grass/dirt/wood footsteps + steep-slope sliding).
- **ZERO collision** for grass, ferns, moss, vines, and canopy leaves.
- Enforce clearance volumes around walkable paths, doorways, and actor spawns.

## 7. Lighting & Art Direction Contract
- In opted-in zones, strip N64 `G_LIGHTING`, `G_FOG`, and neutralize baked N64 vertex lighting (`G_SHADE`).
- De-light PBR albedos into calibrated linear luminance range (`0.04–0.85`).
- `config/art_bible.json`: tactile "puppet-show / analog practical-effects film" direction matching `references/`:
  - Bold chiaroscuro contrast between moody atmospheric backdrops and handcrafted readable characters.
  - Strict **matte-first dielectric roughness (`0.42–0.92`)** for stone/wood/cloth/dirt/foliage (`0.15–0.35` strictly for water, polished metal, eyes, wet edges).
  - Continuous Days 1 -> 3 atmospheric progression (Day 1 crisp morning teal -> Day 2 heavy amber overcast -> Day 3 oppressive crimson-indigo storm).
- `zones/<scene_hex>/lights.json`:
  - Primary Sun/Moon directional key light continuously in FP32 from `z_kankyo.c` (`gSaveContext.save.time` & `day`, eliminating `s8` shadow ticking).
  - Sky Hemisphere IBL bounce.
  - Up to 8 local point lights/object via UBO from live game emitters (Tatl/Tael, torches/braziers, glowing windows, lanterns, pickups) + art-directed bounce/fill lights.

## 8. Deferred Rendering & Linear HDR Pipeline
- **Deferred Rendering Only:** Never call GLES inside `z_room.c` or actor draw-recording code. Queue deferred draw tokens executed inside `libultraship/src/fast/backends/gfx_opengl.cpp`, sharing active depth buffer and matching `libultraship`'s exact projection/widescreen transform.
- **Single Linear HDR Pipeline:** All 3D world passes (legacy Fast3D actors + `.glb` meshes) -> single `RGBA16F` linear HDR FBO -> physical bloom -> minimal algebraic AgX (NO redundant double-gamma `pow(2.2)`/`pow(1/2.2)`) -> 32^3 3D LUT -> ±0.5/255 triangular blue-noise dither to backbuffer 0 -> draw N64 HUD and ImGui strictly AFTER tone mapping.
- Context target: OpenGL ES 3.20 (upgraded from 3.0).

## 9. Zero-Idle Kaggle Discipline
- Never leave interactive Kaggle GPU notebooks open.
- Always run `kaggle kernels push -p ./kaggle_job -t 1800` with `"enable_internet": false`.
- Use portable Linux Blender tarball + compact anonymized asset pool in private Kaggle Datasets.
- Use `pip install kaggle six` and a 10-min `QUEUED` watchdog.

## 10. Engineering Discipline & Checkpoints
- Inspect REAL repo files before writing code or CI YAML.
- Complete ONE checkpoint at a time, then STOP and report exact verified results.
- Keep only the active phase in working context.

## 11. Scene & Area Transition Rule
- Keep Majora's Mask's native scene/area loading transitions intact (do NOT stitch seamless open-world streaming) so each region gets its own isolated visual look (`lights.json`, 32^3 LUT, fog/sky/clouds, particles) and clean memory reset on `OnSceneInit`.
- Use smooth parameter crossfades only between connected rooms within the same scene (`OnRoomInit`).

## 12. Zone 1 (`Z2_LOST_WOODS`, Scene `0x65`) Scope & Reference Rules
- **ENVIRONMENT ONLY:** Do NOT replace or rig Link (`Player`), Epona (`En_Horse`), Tatl/Tael mesh, or Skull Kid (`Dm_Stk`) in Zone 1. DO read Tatl's live world position as a dynamic point-light emitter.
- **References:**
  - Style & Atmosphere: `/sdcard/Download/mm_overhaul/references/zone_0x65/style/` (auto-crop black letterbox bars, HUD icons, and bottom-left banner before sampling palette/exposure/fog/LUT).
  - Callouts: `/sdcard/Download/mm_overhaul/references/zone_0x65/callouts/` (floating geometric green/gold forest motes/spores ONLY; never sample green marker circles).
- **Vision Audit:** Verified `read_file` reads local JPG/MP4 frames natively!

## 13. Ironclad Real-Asset, Alpha, Daylight Catalog & Vision Rules (v11+ — HARD ENFORCED)
1. **100% REAL `.nup` ASSETS ONLY — TOTAL BAN ON PROCEDURAL GEOMETRY:**
   - Blender scripts MUST NOT fabricate ANY land, cliff, tree, pine, trunk, root, cave arch, rock, grass, moss, fern, bush, vine, flower, or leaf mesh using `primitive_*_add`, `bmesh`, `mesh.from_pydata`, `bpy.ops.curve.*`, or `bpy.data.meshes.new`.
   - Hard runtime provenance assertion: every rendered catalog object MUST come directly from an imported `.nup` `.glb` (`assert obj["nup_blind_id"]` and `assert obj.type == 'MESH'`). ONLY exception in catalog scenes: magenta `SCALE_MANNEQUIN_LINK` (`H = 4.4` u) + backdrop grid (excluded from exports).
2. **ALPHA-CUTOUT FOLIAGE & STRICT PROXY/LOD FILTERING:**
   - During silent `.nup` extraction, reject dummy/proxy/collision/far-LOD meshes (`<= 24` tris, 8-vertex cubes, `_Far`, `_Lod`, `_Col`, `Hit`, `Dummy`, `Area`, `Box`, missing UVs, or Kokiri house interiors with doors/windows). Extract **LOD0** real Switch 2 models ONLY.
   - Wire real decoded Switch 2 PBR + Alpha transparency: Albedo (`sRGB` -> Base Color), Alpha channel (`Alpha` -> Principled BSDF `Alpha`, clipped/cutout on canopies, pine needles, grass, ferns, vines, petals so leaves NEVER render as black opaque cards), reconstructed LA Normal (`Non-Color`), Roughness (`Non-Color`), and AO.
3. **ZERO FOG / ZERO LUT / ZERO WISPS / ZERO VIDEO DURING CATALOG & GEOMETRY AUDITS:**
   - Render all catalog sheets in clean, bright, neutral overcast daylight (`#8A9096` sky, soft even sun + ambient fill, NO volumetric fog, NO `.cube` LUT, NO glowing wisps, NO dark moody shadows).
4. **EXACT LINK-LOCKED SCALE TABLE (`H_LINK = 4.4` Blender u = `44` MM u at 10:1):**
   - Magenta `4.4u` Young Link ruler mannequin with horizontal marks at ankle `0.4u`, knee `1.1u`, waist `2.2u`, head `4.4u` beside every tile.
   - Layer 1 (Base Soil/Land): Real `.nup` terrain/ground chunks + soil/moss/dirt/stone-path PBR swatches.
   - Layer 2 (Short Grass): `0.08–0.16 × H_LINK` (`0.35–0.70u`).
   - Layer 3 (Moss Cushions/Pads): `0.04–0.10 × H_LINK` (`0.18–0.44u`).
   - Layer 4 (Purple Wildflowers): `0.12–0.20 × H_LINK` (`0.53–0.88u`, real petal meshes).
   - Layer 5 (Curled Ferns): `0.20–0.42 × H_LINK` (`0.88–1.85u`, knee-to-waist).
   - Layer 6 (Broadleaf Bushes): `0.25–0.45 × H_LINK` (`1.10–2.00u`).
   - Layer 7 (Embedded Mossy Rocks): `0.08–0.22 × H_LINK` (`0.35–0.97u` exposed).
   - Layer 8 (Grooved Cliffs, Boulders, Vines): `2.5–4.0 × H_LINK` (`11–18u`).
   - Layer 9 (Leafy Gnarled Lost Woods Rim Trees): `6.0–10.0 × H_LINK` (`26–44u`, WITH green leafy canopies).
   - Hero Cave (Room 00 Exit): Real `.nup` circular mossy cave tunnel + mossy trunk/root arch pieces (NO houses, NO fake cylinders).
   - Room 02 Only (Conifer/Pine Trees): Real `.nup` pine/conifer trees with real needle branch cards (ONLY for Room 02).
5. **REAL MODEL VISION CHECK ONLY — BAN PYTHON VISUAL GRADING:**
   - FORBIDDEN: writing or relying on Python/PIL/NumPy scripts (`analyze_refs.py`, histograms, SSIM, pixel averages) to approve visuals.
   - Call `read_file` on rendered PNGs AND every reference image in `/sdcard/Download/mm_overhaul/references/zone_0x65/style/` (and `callouts/` if present) in the **EXACT SAME TURN**, write concrete visual observations + explicit rejections, and honor mandatory human approval stops.
