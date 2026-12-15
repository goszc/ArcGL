# Voxy Compatibility

_Last verified: 2026-12-15 UTC from upstream GitHub (`dev` at `1db539c05e`), the
installed `voxy-0.2.19-beta.jar` via read-only `javap`/zip metadata inspection,
and local B580 / 32.0.101.8991 evidence._

## Target and installed package

- Minecraft 26.2 with Fabric Loader 0.19.5, LWJGL 3.4.1, Sodium 0.9.1+mc26.2,
  Iris 1.11.2+mc26.2 and `voxy-0.2.19-beta.jar`.
- Installed JAR metadata (`fabric.mod.json`, read-only): id `voxy`, version
  `0.2.19-beta`, environment `*`, license `All-Rights-Reserved`; depends on
  `minecraft >=26.2- <=26.2`, `fabricloader >=0.14.22`, `fabric-api >=0.91.1`,
  `sodium =0.9.1` or `>=0.9.2- <=0.9.2`; breaks `voxyworldgenv2 =2.2.2`.
  Size 12,662,161 bytes; SHA-256
  `A06E4D93DB88DC22D6CDE6DFE1E58D8428AE271D1F432BBB430735336F4B5C12`.
- Via Fabric Loader, the game reports `voxy_mod_loaded=true` and mod version
  `0.2.19-beta`; in-world pipeline `NormalRenderPipeline`, section renderer
  `MDICSectionRenderer` (local diagnostics captures, see below).
- Original user instance: `%APPDATA%\PrismLauncher\instances\Everything Voxy`
  (never modified by ArcGL scripts).
- Test copy: isolated Prism data root `prism-data/`, lab instance derived from
  Everything Voxy with a fresh instance name/UUID and backed-up config;
  operational test instance is `ArcGL Lab` under the normal Prism data dir
  (see `PROJECT_STATE.md`).

## Licensing boundary

Voxy is all-rights-reserved (`LICENSE.md`: "Do not redistribute"). ArcGL never
copies, vendors, patches, re-packages or redistributes Voxy source or JARs.
Inspecting the installed JAR's class signatures/bytecode for interoperability
and diagnostics is allowed; ArcGL code is independent and must not embed Voxy
code, assets or decompiled bodies. `ArcGL Diagnostics` accesses Voxy only by
reflection against the installed JAR, with no compile dependency.

## Upstream status versus installed version

- Upstream `dev` HEAD: `1db539c05e` (2026-12-09T03:30:35Z, "fix build again").
  No commits after 2026-12-09 were observed on 2026-12-15. Open PR #799 ("Port
  to Minecraft 26.4 and Iris 1.12", opened 2026-12-10) is unmerged and does not
  touch `DepthFramebuffer`.
- Raw upstream `DepthFramebuffer.java` on `dev` still calls only
  `nglClearNamedFramebufferfv` in `clear(float)`; there is no non-DSA fallback.
- The installed 0.2.19-beta bytecode matches that behavior: `DepthFramebuffer`
  has no `glClearBufferfv` reference.
- Commit `141a7a42e2e37bb053cd30470db252d48f4cd4c9` ("Fix Windows Intel depth
  framebuffer clears on Minecraft 26.3", 2026-11-25) exists on GitHub but is
  not merged into `dev`; ArcGL does not use or redistribute it.

## Intercepted dependency and failure mechanism

Voxy calls `org.lwjgl.opengl.ARBDirectStateAccess.nglClearNamedFramebufferfv`
and `org.lwjgl.opengl.ARBIndirectParameters.glMultiDrawElementsIndirectCountARB`
through LWJGL. Because LWJGL obtains function pointers through the provider
library named by `-Dorg.lwjgl.opengl.libname`, ArcGL intercepts these calls
without editing Voxy. The installed Voxy JAR remains byte-for-byte unchanged
and is never included in ArcGL artifacts.

Verified clear path in the installed JAR:

- `DepthFramebuffer.clear(float depth)` calls
  `nglClearNamedFramebufferfv(this.framebuffer.id, GL_DEPTH (6145), 0,
  stack.nfloat(depth))` inside a `MemoryStack` push/pop and performs no
  readback, no error check and no binding change.
- `DepthFramebuffer.clearStencil(int)` analogously calls
  `nglClearNamedFramebufferiv(..., GL_STENCIL (6146), 0, ...)`.
- `DepthFramebuffer` default format is `GL_DEPTH_COMPONENT24` (33190); the
  constructor can take `GL_DEPTH24_STENCIL8` (35056), in which case the
  attachment is `GL_DEPTH_STENCIL_ATTACHMENT` (33306) instead of
  `GL_DEPTH_ATTACHMENT` (36096).
- `VoxyRenderSystem.setupViewport(...)` calls
  `viewport.depthBoundingBuffer.clear(properties.inverseClearDepth())` on the
  direct path, and `BoundRenderer.render(...)` calls the same clear when
  drawing bounds. `RenderProperties.inverseClearDepth()` returns `1.0` when
  reverse-Z is active and `0.0` otherwise (`clearDepth()` returns `0.0` for
  reverse-Z, `1.0` otherwise).
- `RenderProperties.useReverseZ()` is true when no Iris shader pack is enabled
  and Minecraft's `DepthStencilState.DEFAULT.depthTest()` equals
  `CompareOp.GREATER_THAN_OR_EQUAL` (Minecraft 26.2 default reverse-Z).
  `isZero2One()` comes from `GpuDevice.getDeviceInfo().isZZeroToOne()`.
- Local diagnostics captures on B580 / 32.0.101.8991 show
  `RenderProperties[isZero2One=true, isReverseZ=true, useBlockAtlasUVs=false]`,
  viewport depth-bounding texture format `33190` (`GL_DEPTH_COMPONENT24`), and
  pipeline depth texture format `35056` (`GL_DEPTH24_STENCIL8`).

Expected failure without ArcGL: on the tested driver, Voxy's reverse-Z bounds
depth clear to `1.0` is a no-op when the DSA-created depth FBO is not the
current draw framebuffer; the texture stays zero, so the bounds pass (far
depth compare in reverse-Z) cannot write effective section bounds and distant
LOD terrain does not render / is culled (public report #656, reproduced
natively in EXP-0001). The installed driver 32.0.101.8991 is confirmed affected
for the native DSA depth case; full in-game visual A/B with identical cameras
is still pending (see Validation checklist).

## Verified installed-JAR interfaces (read-only `javap`)

Only the exact names below were verified in the installed
`voxy-0.2.19-beta.jar`. Anything not listed must not be assumed; all access is
via reflection and guarded against `Throwable`.

### Render system and holder

`me.cortex.voxy.client.core.IVoxyRenderSystemHolder` (interface):

| Member | Kind | Notes |
|---|---|---|
| `static VoxyRenderSystem getNullable()` | static method | Returns `getNullableHolder() == null ? null : holder.voxy$getRenderSystem()`. Safe null return when no holder/renderer. |
| `static IVoxyRenderSystemHolder getNullableHolder()` | static method | Reads `Minecraft.getInstance().levelRenderer` and casts to the holder interface (mixin is on `LevelRenderer`). Call on client thread only. |
| `VoxyRenderSystem voxy$getRenderSystem()` | abstract | Implemented by the `LevelRenderer` mixin. |
| `void voxy$shutdownRenderer()` / `void voxy$createRenderer()` / `void voxy$setWorld(Level)` | abstract | Lifecycle methods; **do not call** from diagnostics (would mutate game state). |

`me.cortex.voxy.client.core.VoxyRenderSystem` (class):

| Member | Kind | Notes |
|---|---|---|
| `Viewport<?> getViewport()` | public method | Returns `null` while `IrisUtil.irisShadowActive()` is true; otherwise `viewportSelector.getViewport()`. |
| `WorldEngine getEngine()` | public method | Returns the backing world engine (`worldIn`). |
| `void addDebugInfo(List<String>)` | public method | Appends Voxy's debug lines (see "Debug output reference"). Also invokes `TimingStatistics.update()`; call only on the render/client thread and prefer once per snapshot. |
| `static float getVanillaRenderDistance()` | public static method | Vanilla render distance accessor. |
| `void setRenderDistance(float)` | public method | Calls `renderDistanceTracker.setRenderDistance((int)Math.ceil(f + 1.0))`. |
| `Viewport<?> setupViewport(Matrix4fc, Matrix4fc, FogParameters, int, int, double, double, double)` | public method | Per-frame setup; not for diagnostics. |
| `void renderOpaque(Viewport<?>, int, int)` | public method | Render path; not for diagnostics. |
| `void shutdown()` | public method | Destructive; never call from diagnostics. |
| `public final StreamedBoundStore visbleSectionStream` | public field | Note upstream typo `visble`. Bound-renderer section store; may be null. `StreamedBoundStore.getCount()` returns its internal `count >> 1` (bytecode); semantic unit not verified against other counters, so do not present it as canonical visible-section count yet. |

Private fields observed (reflection-only; not public API): `worldIn`,
`modelService` (`ModelBakerySubsystem`), `renderGen`
(`RenderGenerationService`), `geometryData` (`IGeometryData`; runtime class
`BasicSectionGeometryData`), `nodeManager` (`AsyncNodeManager`),
`nodeCleaner`, `traversal` (`HierarchicalOcclusionTraverser`),
`renderDistanceTracker`, `boundOutlineRenderer`, `columnStreamedBoundStore`,
`viewportSelector`, `pipeline` (`AbstractRenderPipeline`; runtime class
`NormalRenderPipeline` with Iris when shaders are active), `properties`
(`RenderProperties`). `VoxyRenderSystem` creates `AsyncNodeManager(2097152,
geometryData, renderGen)` and `RenderDistanceTracker(40, minSectionY>>5,
(maxSectionY-1)>>5, addTLN, remTLN)`, then calls
`setRenderDistance(VoxyConfig.CONFIG.sectionRenderDistance)`.

### VoxyConfig

`me.cortex.voxy.client.config.VoxyConfig`:

- `public static VoxyConfig CONFIG` (static field; still guard for null).
- Public fields: `boolean enabled`, `boolean enableRendering`, `boolean
  ingestEnabled`, `float sectionRenderDistance`, `int serviceThreads`, `float
  subDivisionSize`, `String fogMode`, `boolean dontUseSodiumBuilderThreads`,
  `String ssaoMode`.
- Public methods: `getSSAOMode()`, `setSSAOMode(SSAO.SSAOMode)`, `getFogMode()`,
  `setFogMode(NormalRenderPipeline.FogMode)`, `save()`, `isRenderingEnabled()`.
- Diagnostics should only read fields; calling `save()` writes user config
  and is not needed for benchmark isolation.

### RenderProperties

`me.cortex.voxy.client.core.RenderProperties` (record):

- `static RenderProperties getRenderProperties()`; accessors `isZero2One()`,
  `isReverseZ()`, `useBlockAtlasUVs()`.
- `clearDepth()` = `0.0f` if reverse-Z else `1.0f` (scene depth clear value).
- `inverseClearDepth()` = `1.0f` if reverse-Z else `0.0f` (used for
  `depthBoundingBuffer.clear(...)`).
- `closerEqualDepthCompare()` = `GL_GEQUAL` (518) if reverse-Z else
  `GL_LEQUAL` (515); `closerDepthCompare()` = `GL_GREATER` (516) else
  `GL_LESS` (513); `furtherDepthCompare()` = `GL_LESS` (513) else `GL_GREATER`
  (516).
- `toString()` yields e.g. `RenderProperties[isZero2One=true, isReverseZ=true,
  useBlockAtlasUVs=false]`.

### Viewport and depth attachments

`me.cortex.voxy.client.core.rendering.Viewport<A extends Viewport<A>>`:

- Public fields: `final HiZBuffer hiZBuffer`; `final DepthFramebuffer
  depthBoundingBuffer`; `int width`, `int height`, `int frameId`;
  `Matrix4f vanillaProjection`, `projection`, `modelView`; `final
  FrustumIntersection frustum`; `final Vector4f[] frustumPlanes`; `double
  cameraX`, `cameraY`, `cameraZ`; `FogParameters fogParameters`; `final
  Matrix4f MVP`; `final Vector3i section`; `final Vector3f innerTranslation`.
- Public methods: `setVanillaProjection(Matrix4fc)`, `setProjection(Matrix4f)`,
  `setModelView(Matrix4fc)`, `setCamera(double,double,double)`,
  `setScreenSize(int,int)`, `setFogParameters(FogParameters)`, `update()`,
  `final delete()`, abstract `GlBuffer getRenderList()`.

`me.cortex.voxy.client.core.rendering.util.DepthFramebuffer`:

- `public final GlFramebuffer framebuffer` (`GlFramebuffer.id` is a `public
  final int`).
- Constructors `DepthFramebuffer()` (depth type `GL_DEPTH_COMPONENT24`, 33190)
  and `DepthFramebuffer(int depthType)`.
- `boolean resize(int width, int height)` allocates
  `new GlTexture().store(depthType, 1, width, height)`, attaches it to
  `framebuffer` and calls `.verify()`.
- `GlTexture getDepthTex()` (null before `resize`); `GlTexture` exposes `public
  final int id`, `getWidth()`, `getHeight()`, `getLevels()`, `getFormat()`,
  `getPixelTransferFormat()`. Static `GlTexture.getCount()` and
  `GlTexture.getEstimatedTotalSize()`; `GlBuffer` exposes `public final int
  id`, `size()`, static `GlBuffer.getCount()`, `GlBuffer.getTotalSize()`.
- `int getFormat()`, `int getDepthAttachmentType()`, `void bind()` (binds
  `GL_FRAMEBUFFER`), `void free()`, `void clear(float)`, `void clearStencil(int)`.
- **Depth-bounds target (the #656 target):** reachable without reflection as
  `VoxyRenderSystem.getViewport().depthBoundingBuffer`; its framebuffer id is
  `...depthBoundingBuffer.framebuffer.id` and its texture id/dimensions/format
  come from `...getDepthTex()`. In local captures on 1920x1080 this was format
  33190 (`GL_DEPTH_COMPONENT24`), FBO id 25, texture id 720.
- **Scene depth target:** `AbstractRenderPipeline.fb` is a public final
  `DepthFramebuffer` constructed with `GL_DEPTH24_STENCIL8` (35056); the
  pipeline is only reachable via the private `VoxyRenderSystem.pipeline`
  field, so diagnostics that need it must use reflection. In local captures it
  was FBO id 22, texture id 721, 1920x1080, format 35056. Treat it as
  secondary; the bounds target is the primary diagnostic for the DSA clear
  defect.

### MDIC section renderer and viewport

`me.cortex.voxy.client.core.rendering.section.backend.mdic.MDICSectionRenderer`:

- Public constants: `FACTORY`, `OPAQUE_DRAW_COUNT = 400000`,
  `TRANSLUCENT_DRAW_COUNT = 100000`, `TEMPORAL_DRAW_COUNT = 100000`.
- Private constants verified: `TRANSLUCENT_OFFSET = 400000` and
  `TEMPORAL_OFFSET = 500000` draw-call indices (each command is 20 bytes, so
  8,000,000 and 10,000,000 bytes); `STATISTICS_BUFFER_BINDING = 8`.
- Public methods: `renderOpaque(MDICViewport)`, `renderTranslucent(MDICViewport)`,
  `buildDrawCalls(MDICViewport)`, `renderTemporal(MDICViewport)`,
  `addDebug(List<String>)`, `createViewport()`, `free()`.
  `addDebug` only calls `AbstractSectionRenderer.addDebug`, which is an empty
  `return` — it emits **no** lines.
- Actual indirect calls issued in build/render (from bytecode):
  - Opaque (`renderOpaque` → `renderTerrain(viewport, 0L, 12L, Math.min(400000,
    (int)(sectionCount * 4.4 + 128)))`):
    `glMultiDrawElementsIndirectCountARB(GL_TRIANGLES (4), GL_UNSIGNED_SHORT
    (5123), indirect=0, drawcount=12, maxdrawcount=min(400000, (int)(sectionCount*4.4+128)), stride=0)`.
  - Translucent: `glMultiDrawElementsIndirectCountARB(4, 5123,
    indirect=8000000, drawcount=16, maxdrawcount=min(100000, sectionCount),
    stride=0)`.
  - Temporal (`renderTemporal` → `renderTerrain(viewport, 10000000L, 20L,
    Math.min(100000, sectionCount))`): same signature with
    `indirect=10000000, drawcount=20`.
  - `renderOpaque`/`renderTranslucent`/`renderTemporal` return immediately if
    `geometryData.getSectionCount() == 0`.
  - `buildDrawCalls` also issues `glDrawElementsIndirect(4, GL_UNSIGNED_BYTE,
    24)` for the cull pass and `glDispatchComputeIndirect(0)` for command
    generation/prefix sum; `glBindBuffer(GL_DRAW_INDIRECT_BUFFER,
    drawCountCallBuffer.id)` is used for the indirect dispatch.
- Private coincident buffers: `uniform`, `distanceCountBuffer`,
  `statisticsBuffer` (for `RenderStatistics`), shaders.

`me.cortex.voxy.client.core.rendering.section.backend.mdic.MDICViewport` extends
`Viewport<MDICViewport>`:

- Public final `GlBuffer` fields and constructor allocation sizes: 
  `drawCountCallBuffer` (1024 bytes), `drawCallBuffer` (12,000,000 bytes),
  `positionScratchBuffer` (3,200,000 bytes), `indirectLookupBuffer` (800,004
  bytes), `visibilityBuffer` (`maxSectionCount * 4` bytes).
- Constructor `MDICViewport(RenderProperties, int maxSectionCount)`;
  `getRenderList()` returns `indirectLookupBuffer`.
- Public buffers give reliable byte sizes without reflection; their contents
  are GPU-generated and must not be read back in live/clean runs.

### Node managers

`me.cortex.voxy.client.core.rendering.hierachical.AsyncNodeManager`:

- `public final int maxNodeCount` (Voxy creates it with 2,097,152).
- Public methods: `tick(GlBuffer, NodeCleaner)`, `getCurrentMaxNodeId()`,
  `getUsedGeometryCapacity()`, `getGeometryCapacity()`, `hasWork()`,
  `addDebug(List<String>)`, `start()`, `stop()`, `submitRequestBatch(...)`,
  `submitRemoveBatch(...)`, `addTopLevel(long)`, `removeTopLevel(long)`,
  `setTLNAddRemoveCallbacks(...)`, `worldEvent(...)`.
- `addDebug(List<String>)` appends
  `"UC/GC,#N: <usedGeometryCapacity/1048576>/<geometryCapacity/1048576>,<geometryData.getSectionCount()>"`
  (used MiB / capacity MiB / section count).
- Private field `manager` (`NodeManager`); not exposed publicly.

`me.cortex.voxy.client.core.rendering.hierachical.NodeManager`:

- Public constants `NULL_GEOMETRY_ID`, `EMPTY_GEOMETRY_ID`, `NULL_REQUEST_ID`,
  `SENTINEL_EMPTY_CHILD_PTR`, `NODE_ID_MSK`; `public final int maxNodeCount`.
- Public methods include `insertTopLevelNode(long)`, `removeTopLevelNode(long)`,
  `processGeometryResult(...)`, `processChildChange(...)`,
  `processRequest(long)`, `removeNodeGeometry(long)`, `writeChanges(GlBuffer)`,
  `getCurrentMaxNodeId()`, `addDebug(List<String>)`, `verifyIntegrity()`,
  `setTLNCallbacks(...)`.
- `addDebug(List<String>)` appends `"NC/IF: <activeSectionMap.size()>/<singleRequests.count()+childRequests.count()>"`
  ("NC/IF" = node count / in-flight requests, per argument order). Note:
  `AsyncNodeManager.addDebug` does **not** call `NodeManager.addDebug`, so this
  line is not produced by `VoxyRenderSystem.addDebugInfo`; reaching it requires
  reflecting `AsyncNodeManager.manager` and calling `addDebug`.

### WorldEngine

`me.cortex.voxy.common.world.WorldEngine` (reached publicly via
`VoxyRenderSystem.getEngine()`):

- `public int getActiveSectionCount()` returns
  `sectionTracker.getLoadedCacheCount()`.
- `public void addDebugData(List<String>)` appends
  `"ACC/SCC: <loadedCacheCount>/<secondaryCacheSize>"`.
- `public boolean isLive()`, `isWorldUsed()`, `isWorldIdle()`, `markActive()`,
  `acquireRef()`, `releaseRef()`, `getMapper()`, `saveSection(...)`,
  `acquireIfExists(...)`, `acquire(...)`, `free()`; static `getWorldSectionId`,
  `getLevel`, `getX`, `getY`, `getZ`, `pprintPos`.
- Public final fields: `SectionStorage storage`, `VoxyInstance instanceIn`.
- Diagnostics should call `getActiveSectionCount()`/`isLive()`/`addDebugData`
  from the client thread; avoid `acquire`/`free`/callback mutation.

### RenderStatistics and GPUTiming (Voxy's own optional debug telemetry)

`me.cortex.voxy.client.RenderStatistics`:

- `public static boolean enabled` (default `false`).
- `public static final int[] hierarchicalTraversalCounts`,
  `hierarchicalRenderSections`, `visibleSections`, `quadCount` — each
  allocated as `new int[5]` (five LOD bins; Voxy's debug formatter reverses
  them via `flipCopy`, so printed order is reversed relative to array order;
  the Java bytecode does not name the bins).
- `public static void addDebug(List<String>)`: returns immediately unless
  `enabled`; otherwise appends four lines in order:
  `"HTC: [<hierarchicalTraversalCounts reversed, comma-joined>]"`,
  `"HRS: [<hierarchicalRenderSections reversed>]"`,
  `"VS: [<visibleSections reversed>]"`, `"QC: [<quadCount reversed>]"`.
- How arrays are populated: only when `enabled`:
  - `MDICSectionRenderer.buildDrawCalls` zeroes `statisticsBuffer`, binds it at
    binding 8 and the command-gen shader writes statistics; after a memory
    barrier it queues `DownloadStream.INSTANCE.download(statisticsBuffer,
    lambda)`; the callback copies ints `[0..4]` into `visibleSections` and
    ints at byte offset 20 (`[5..9]`) into `quadCount`.
  - `HierarchicalOcclusionTraverser` defines `HAS_STATISTICS` and reads
    `hierarchicalTraversalCounts` (ints `[0..4]`) and
    `hierarchicalRenderSections` (byte offset 20, ints `[5..9]`) from its own
    statistics download.
  - `AbstractRenderPipeline.runPipeline` calls `DownloadStream.tick()`; values
    therefore update after asynchronous GPU download completes (not
    frame-synchronous; expect one or more frames of latency).
- Enabling: Voxy's debug entry `voxy:gpu_debug` via `DebugEntries.onRebuild`
  (status != NEVER) toggles both `RenderStatistics.enabled` and
  `GPUTiming.INSTANCE.setEnabled(...)`. ArcGL Diagnostics can also set
  `RenderStatistics.enabled = true` via reflection for a diagnostic pass, but
  this adds Voxy's statistics buffer zeroing/SSBO writes/fence-and-download
  path — **do not enable during clean benchmark runs**.

`me.cortex.voxy.client.core.util.GPUTiming`:

- `public static GPUTiming INSTANCE`.
- `public void setEnabled(boolean)`, `marker()`, `marker(String)`,
  `String getDebug()`, `tick()`, `free()`.
- `getDebug()` returns `""` while disabled; otherwise formats `"GpuTime:
  [<label>:<value>,...]"` with `%.2f` values. Values come from timestamp
  query deltas converted to milliseconds (`delta_ns / 1_000_000.0`) smoothed as
  `max(new, old*0.99 + new*0.01)` (so jumps upward are tracked immediately).
- Markers seen in `MDICSectionRenderer.buildDrawCalls`: `"OT"` (after the prep
  compute), `"CG"` (after the cull indirect draw), `"TS"` (after command
  generation / statistics download). Labels are internal implementation
  details, not a public contract.
- Only enabled via `voxy:gpu_debug` or `setEnabled`; enabling adds timestamp
  queries/readbacks and must stay off in clean measurement runs.

### Debug output reference

`VoxyRenderSystem.addDebugInfo(List<String>)` call order verified from
bytecode:

1. `Buf/Tex [#/Mb]: [<GlBuffer.getCount()>/<GlBuffer.getTotalSize()/1000000>],[<GlTexture.getCount()>/<GlTexture.getEstimatedTotalSize()/1000000>]`
2. `ModelBakerySubsystem.addDebugData(list)` (queue/model debug lines; format
   not fully extracted — treat lines as opaque)
3. `RenderGenerationService.addDebugData(list)` (adds `"RSSQ/TFC: <a>/<b>"`;
   arguments are the generation service's queue/task counters, labels not
   expanded in the JAR)
4. `AsyncNodeManager.addDebug(list)` → `"UC/GC,#N: <usedMiB>/<capacityMiB>,<sectionCount>"`
5. `AbstractRenderPipeline.addDebug(list)`:
   - `sectionRenderer.addDebug(list)` → no lines for MDIC
   - `HierarchicalOcclusionTraverser.addDebug(list)` → adds a warning line only
     when `topNodeCount > idx2topNodeMapping.length / 2` (label `TLN#`), not
     normally
   - `RenderStatistics.addDebug(list)` → `HTC:`/`HRS:`/`VS:`/`QC:` lines only
     when `RenderStatistics.enabled`
6. `TimingStatistics.update()` then appends (order verified):
   - `"Voxy frame runtime (millis): <dynamic>, <main>, <postDynamic>, <all>"`
   - `"Extra time: <A>, <B>, <C>, <D>"`
   - `"Extra 2 time: <E>, <F>, <G>, <H>, <I>"`
   (from `TimingStatistics` static `TimeSampler`s `all`, `main`, `dynamic`,
   `postDynamic`, `A`..`I`; `TimeSampler` exposes `start()`, `stop()`,
   `subtract(TimeSampler)`, `double getRolling()`, `String pVal()`.)
7. `GPUTiming.INSTANCE.getDebug()` (empty unless enabled)
8. `PrintfDebugUtil.addToOut(list)` (only when system property
   `voxy.enableShaderDebugPrintf=true`, default false; diagnostic shader printf
   injection, not used here).

Related debug infrastructure:

- `me.cortex.voxy.client.DebugEntries` registers `voxy:version`,
  `voxy:debug` (`VoxyDebugScreenEntry`) and `voxy:gpu_debug`.
  `VoxyDebugScreenEntry.display` calls `VoxyInstance.addDebug(list)` (group
  `voxy:instance_debug`) and, when a render system exists,
  `VoxyRenderSystem.addDebugInfo(list)` (group `voxy:render_debug`).
- `RenderDistanceTracker`: public `setRenderDistance(int)` and
  `boolean setCenterAndProcess(double, double)`; private fields `tracker`
  (`RingTracker`), `renderDistance`, `posX`, `posZ`; `VoxyRenderSystem` creates
  it with `processRate=40`, min/max section Y derived from the level, and
  top-level-node callbacks. Note: directly calling
  `tracker.setRenderDistance(int)` sets the tracker's section count exactly,
  whereas public `VoxyRenderSystem.setRenderDistance(float f)` sets
  `ceil(f + 1)`. Current `VoxyInspector.setLodDistance(int)` calls the private
  tracker directly with clamped integer sections; if exact parity with Voxy's
  public API/config semantics is required, prefer the public float method or
  document the one-section offset clearly.
- `Capabilities` public fields observed in local captures on B580/8991 in-game
  GL 3.3.0 context: `isIntel=true`, `indirectParameters=true`, `compute=true`,
  `subgroup=true`, `INT64_t=false`, `meshShaders=false`, `sparseBuffer=false`,
  `canQueryGpuMemory=false`, `totalDedicatedMemory=-1`, `totalDynamicMemory=-1`,
  `ssboMaxSize=1073741824`, `ssboBindingAlignment=4`. `INT64_t` is set by
  test-compiling a compute shader requiring `GL_ARB_gpu_shader_int64`; on this
  driver/context that compile fails and emits a KHR_debug `SHADER_ID_COMPILE`
  message, which is Voxy's feature probe failing soft, not the Voxy
  `DepthFramebuffer` defect.

## Guidance for ArcGL Diagnostics

Verified vs currently missing in the diagnostics mod (implementation owned by
other agents; this section records interfaces and observed gaps, no invented
hooks):

- **Reliable without reflection hacks:** `IVoxyRenderSystemHolder.getNullable()`,
  `VoxyRenderSystem.getEngine()/getViewport()/addDebugInfo(List)`,
  `VoxyConfig.CONFIG` public fields, `RenderProperties.getRenderProperties()`,
  viewport public fields (`width`, `height`, `frameId`, `cameraX/Y/Z`,
  `depthBoundingBuffer`), `depthBoundingBuffer.framebuffer.id` and
  `getDepthTex()`, viewport public buffers and their `size()`,
  `WorldEngine.getActiveSectionCount()/isLive()/addDebugData(List)`,
  `RenderStatistics` public static arrays/enabled, `GPUTiming.INSTANCE.getDebug()`,
  MDIC draw-count constants.
- **Already used reflection in `VoxyInspector.java` (verified valid):**
  private fields `pipeline`, `pipeline.sectionRenderer`, `statisticsBuffer`,
  `pipeline.fb`, `renderDistanceTracker.renderDistance`, `nodeManager`,
  `geometryData`, `RenderDistanceTracker.setRenderDistance(int)`. Note:
  calling `renderSystem.addDebugInfo(list)` already runs
  `pipeline.addDebug(list)` (which calls `sectionRenderer.addDebug` and
  `traversal.addDebug`); the current mod also calls `pipeline.addDebug` and
  `sectionRenderer.addDebug` explicitly, duplicating/adding no new lines.
- **Available but not yet consumed by the diagnostics mod:**
  - `RenderStatistics.enabled` + four `int[5]` arrays (`HTC`, `HRS`, `VS`,
    `QC`) and/or the four formatted debug lines when `enabled` is true. These
    are the verified route to Voxy-computed visible/rendered-section, quad and
    traversal counts; they are delayed GPU-download statistics, valid only
    after Voxy's debug path is enabled and warmed up.
  - `GPUTiming.INSTANCE.setEnabled(true)`/`getDebug()` for Voxy's own pass
    timings (`GpuTime: [...]`).
  - `AsyncNodeManager` public methods `getCurrentMaxNodeId()`,
    `getUsedGeometryCapacity()`, `getGeometryCapacity()`, `hasWork()` (requires
    reflecting private `nodeManager`), and `NodeManager.addDebug` via
    `AsyncNodeManager.manager` for `NC/IF` line.
  - `Viewport.depthBoundingBuffer` public access for the bounds depth texture.
- **Honesty rules:** values that are not exposed or not sampled remain `null`
  with a reason. Do not label `RenderStatistics` entries as exact per-LOD
  counts without empirical verification; do not report GPU command counts
  without a deliberate diagnostic readback; never block the render thread on
  HTTP or per-frame GPU readbacks.
- **Threading:** resolve Voxy objects, read mutable fields, toggle
  debug paths, call `addDebugInfo` and do any GL queries/readbacks on the
  client/render thread via the mod's scheduled task mechanism; cache the
  resulting JSON snapshot for HTTP. `getViewport()` can return `null` (Iris
  shadow pass); handle it.
- **Proposed depth-bounds diagnostic (design only, not yet implemented):** on
  the render thread at a quiescent point (diagnostic/screenshot pass only),
  get `viewport = VoxyRenderSystem.getViewport()`; require non-null; read
  `w=viewport.width`, `h=viewport.height`, `fbo = viewport.depthBoundingBuffer.framebuffer.id`,
  `tex = viewport.depthBoundingBuffer.getDepthTex()` (non-null) and
  `tex.id`/`getFormat()`/`getWidth()`/`getHeight()`; save GL texture and pixel
  pack state, read level 0 with `glGetTextureImage` (LWJGL
  `ARBDirectStateAccess`/`GL45C`, or bind texture + `glGetTexImage`) into a
  float buffer, restore state, and classify samples (all-zero, all
  clear-value, min/max/mean, non-zero fraction). Expected clear value is
  `RenderProperties.getRenderProperties().inverseClearDepth()` (`1.0` in
  reverse-Z). Without ArcGL's workaround a cleared-but-unrendered bounds target
  is all `0.0` on driver 8991; with the workaround/bounds pass, samples contain
  the clear value and bounds depth writes. Synchronous readback is expensive:
  expose only via an explicit diagnostic endpoint/pass, never in benchmark
  loops, and preserve GL errors (drain only our own probe errors via
  `glGetError` loop, never consume the application's pre-existing error state
  except through the approved diagnostics policy). Treat results as diagnostic
  evidence, not a visual correctness substitute.

## Validation checklist

- [x] Baseline/proxy launch logs show Intel vendor/renderer, B580 and driver
      version, and ArcGL provider loaded (local `build/diag/arcgl.log`).
- [ ] Baseline Voxy produces LOD ingest logs and non-zero draw stats
      (`RenderStatistics` not yet enabled in diagnostics snapshots).
- [ ] Baseline distant terrain beyond vanilla render distance is missing
      (local single-run captures exist under `reports/local/experiments/`;
      full visual comparison still pending).
- [ ] With ArcGL framebuffer workaround enabled, distant terrain appears
      (same).
- [ ] Camera-path framebuffer captures from identical seed/location compare
      terrain, water, lighting, LOD transitions, transparency and shadows
      (headless-first direct OpenGL framebuffer export; visible-window fallback
      only with documented blocker and owner approval). Existing captures had
      differing camera orientation/pitch and are not yet valid A/B evidence.
- [ ] Depth-bounds readback before/after workaround (proposed above).
- [ ] No new GL errors, crashes or shutdown hangs over extended run; existing
      KHR_debug capture shows only Voxy's int64 probe shader compile error.

Note: `reports/local/experiments/native_noiris.json` and
`workaround_noiris.json` are recent Stage C diagnostics captures (B580 /
32.0.101.8991, Voxy 0.2.19-beta, No Iris, 1920x1080, section render distance
12.25). They are single captures with different camera pitch/yaw and on-screen
state, so they are **not** clean benchmark or visual-equivalence evidence;
use them only as interface/telemetry samples.

## Indirect draw investigation

Voxy's indirect draw path submits GPU-generated commands with
`glMultiDrawElementsIndirectCountARB`. Public reports (#333, IGCIT #1350) claim
high cost on Arc B580 but lack native evidence. A generic substitution with
`glMultiDrawElementsIndirect(drawcount=maxdrawcount)` is **not safe** unless
the true count is known without sync readback, inactive command entries are
guaranteed inert, and buffer/barrier semantics match (see
`reports/research.md` Section 5 and `docs/driver-bugs.md`). Verified installed
Voxy call parameters are listed above for building faithful microbenchmarks
(opaque maxdrawcount formula depends on `sectionCount`, offsets 0/8,000,000/
10,000,000, count offsets 12/16/20, stride 0). ArcGL benchmarks before
considering any change and prefers an application-specific integration over
unsafe generic replacement.
