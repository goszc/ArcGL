# Voxy Compatibility

## Target

- Minecraft 26.2 with Fabric Loader 0.19.5, LWJGL 3.4.1, Sodium 0.9.1+mc26.2,
  Iris 1.11.2+mc26.2 and `voxy-0.2.19-beta.jar`.
- Original user instance: `%APPDATA%\PrismLauncher\instances\Everything Voxy`
  (never modified by ArcGL scripts).
- Test copy: isolated Prism data root `prism-data/`, lab instance derived from
  Everything Voxy with a fresh instance name/UUID and backed-up config.

## Intercepted dependency

Voxy uses LWJGL's `ARBDirectStateAccess` and `ARBIndirectParameters` bindings.
Because LWJGL obtains function pointers through the provider library, ArcGL can
intercept `nglClearNamedFramebufferfv` and `nglMultiDrawElementsIndirectCountARB`
without editing Voxy. The installed Voxy JAR remains byte-for-byte unchanged and
is never included in ArcGL artifacts.

## Expected failure without ArcGL

On the tested driver, Voxy's `DepthFramebuffer.clear` uses the named DSA clear
on a DSA-created immutable depth texture while another FBO is bound, matching
EXP-0001. Public report #656 observed missing distant terrain with the same
mechanism. In-game reproduction on our instance is tracked in `EXPERIMENTS.md`.

## Validation checklist

- [ ] Baseline launch log shows Intel vendor/renderer, B580 and driver version.
- [ ] Baseline Voxy produces LOD ingest logs and non-zero draw stats.
- [ ] Baseline distant terrain beyond vanilla render distance is missing.
- [ ] With ArcGL framebuffer workaround enabled, distant terrain appears.
- [ ] Camera-path screenshots from identical seed/location compare terrain,
      water, lighting, LOD transitions, transparency and shadows.
- [ ] No new GL errors, crashes or shutdown hangs over extended run.

## Indirect draw investigation

Voxy's indirect draw path submits GPU-generated commands with
`glMultiDrawElementsIndirectCountARB`. Public reports (#333, IGCIT #1350) claim
high cost on Arc B580 but lack native evidence. A generic substitution with
`glMultiDrawElementsIndirect(drawcount=maxDrawCount)` is **not safe** unless
inactive command entries are guaranteed zeroed and synchronization/buffer
visibility semantics match. ArcGL benchmarks before considering any change and
prefers an application-specific integration over unsafe generic replacement.
