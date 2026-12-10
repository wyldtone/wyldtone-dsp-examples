# Amp Collection (Wyldtone WAP)

**Amp Collection** is a single stereo Wyldtone WebAssembly plugin with 15 algorithmic amp models:
12 revised voicings from [Dan Michael's 0xFX](https://github.com/averagenative/0xFX) and
3 original Wyldtone bass amp voicings.
Select the model through the `Amp Model` **Choice** parameter; there are no
neural NAM files and no external Cabinet/IR dependencies.

## Included models (Choice order)

| Choice | Amp |
| ---: | --- |
| 0 | Fullerton Clean |
| 1 | British Crunch |
| 2 | Southwest Lead |
| 3 | Essex Chime |
| 4 | Tweed Blues |
| 5 | Meridian High Gain |
| 6 | Citrus Roar |
| 7 | Citrus Terror |
| 8 | Regent 800 |
| 9 | Solar Monolith |
| 10 | Eclipse Drone |
| 11 | Emerald Ratrod Deluxe |
| 12 | Heritage 300 (Bass) |
| 13 | Solid 800 (Bass) |
| 14 | Nordic Drive (Bass) |

The first twelve models come from the original 0xFX C99 `amp.c` and `biquad.c`,
kept in `vendor/0xfx` with a trimmed derivative header. Upstream source
revision: `5b248779c96dce6e64d0ed29cfa598014dc4d3c4`. The adapter uses
its own per-channel DSP states, a short crossfade on model selection and the
WAP stereo bus ABI. Audio-thread processing performs no allocations.

## Parameters

`Amp Model` is a real WAP `Choice` with the upstream's original names and the three appended bass choices.
The other fixed host-visible normalized parameters are `Gain`, `Volume`,
`Bass`, `Mid`, `Treble`, `Presence`, `Sag`, `Master`, `Cut`,
`Tone`, `Feedback` and the appended **Oversampling** Choice (Off / 2x / 4x).
The previous 13 parameter IDs/indices, stable plugin ID and original model choice indices (0–11) remain unchanged. Version 0.2.1 appends Input Trim at index 13 (-18 to +6 dB, default 0 dB). The model choice range is now 0–14; normalized ABI values differ, so use integer choice indices and exact version resolution rather than reusing old normalized automation. Existing 1x oversampling default is retained.


**Model-specific parameters:** Cut affects Essex Chime, Tone affects Citrus
Terror and Feedback affects Eclipse Drone. Essex Chime now has independently voiced bass/mid/treble shelves and a separate Cut. Citrus Terror uses complementary tilt shelves and independent Presence. These are exposed on all models
because WAP parameter schemas are static. `Bright` is deliberately omitted:
the original 0xFX `amp.c` declares that parameter but does not implement
any processing behavior for it. Other model-dependent parameters may also
be inactive.

The copied upstream `amp.c` includes a documented **MIT-derived Sag
fix**: supply-voltage droop now follows the target voltage under signal load.
Upstream compared envelope load to supply voltage, so Sag could remain
inactive. `tests/native_amp_test.cpp` contains a sustained-signal A/B test.

The current SDK on `main` compiles the vendored `.c` files as C99
using Emscripten `emcc` before linking the C++ WAP adapter. Use an
up-to-date SDK checkout to ensure both C99/C++ compilation and license
notice packaging are available.

The Wyldtone adapter provides streaming FIR anti-aliasing with Off (1x),
2x and 4x modes. Its two-stage 63-tap linear-phase half-band filters bracket
the complete nonlinear amp DSP (including preamp, tone stack and power amp).
The default is 1x for backward compatibility. 2x and 4x cost extra CPU, and
not every model benefits equally.

**Important latency limitation:** 2x introduces 31 input-rate samples and
4x introduces 46 samples of linear-phase group delay. Older WAP hosts without the new optional latency ABI cannot compensate this plugin. Parallel
dry/wet or split/mix processing may produce comb filtering when oversampling
is enabled. New SDK/Host latency exports allow automatic parallel-path compensation.
On older Wyldtone hosts without latency compensation, leave
oversampling Off for phase-critical parallel routing. Switching quality uses
a short crossfade but can still change path alignment.

## DSP revision 0.2.0 — listening candidate

The passive Fender/Marshall TMB circuit now follows the topology in
Yeh & Smith, [Discretization of the '59 Fender Bassman Tone Stack](https://www.dafx.de/paper-archive/2006/papers/p_001.pdf),
DAFx 2006, Fig. 1. Wyldtone independently derives the capacitor-state
equations and discretizes them with trapezoidal integration. The 3x3 solve
runs at control rate, preserving capacitor states while controls move.
The bass pot has an audio taper (10% resistance at noon). This replaces the
previous incorrect low-pass-like transfer function. Double-precision
biquads are used for the remaining shelves and filters.

All models use individually voiced input/interstage coupling and bandwidth
filters. British Crunch/Tweed Blues use genuinely asymmetric soft
saturation, the former hard-clipping models use smooth biased saturation,
and Master drives a nonlinear power stage with dynamic compression/sag.
Volume is post-power trim. Continuous controls are smoothed over 12 ms;
filter coefficients update at 0.5 ms intervals when moving.

This is still a reduced algorithmic model, not a measured replica or NAM
capture. The voicings and gain staging are listening candidates, especially
Fullerton Clean, British Crunch and Meridian High Gain. They are NOT approved
factory sounds yet. Native tests cover stability and circuit response, not
perceived quality or real-time WASM CPU. Compare at matched output loudness
with the same external cabinet IR. Try 4x oversampling for high gain, 2x for
lower CPU, and verify device headroom before adopting either.

The stable plugin ID and parameter IDs/indexes remain unchanged, but version
0.2.0 deliberately changes the sound. Do not silently substitute it for
0.1.0 in exact-version presets or publish it as an Essentials update until
listening and performance acceptance. Existing 1x default is retained.

## Guitar gain-sweep correction

Listening feedback on Southwest Lead exposed a steep rise in level at the
top of the Gain range. The supplied 32-bit float rig recording peaked at
about +7.7 dBFS; this is a full-scale overrun, not proof of clipping inside
the amp itself, since external cabinet/output gain can contribute.

The multi-stage guitar voicings now use a more progressive first-stage
gain law with a smaller subsequent-stage adjustment and fixed interstage
attenuation. Southwest Lead, Meridian High Gain, British Crunch, Citrus
Roar, Regent 800 and Emerald Ratrod Deluxe have lower net recovery-stage
gains. Four-stage small-signal knob range is reduced from ~64 to ~38 dB
(before the nonlinearity and filters). The other clean two-stage preamp
voicings retain their drive law. Guitar Volume is now a linear, calibrated
post-power trim (maximum multiplier 0.45 instead of 2.0), leaving more
headroom rather than introducing an automatic limiter. Expect a lower
maximum output level; match loudness for comparisons. The bass path is
unchanged.

The tests exercise hot guitar-like multi-tone signals across a continuous
Gain sweep with Master and Volume at maximum, checking sustained output,
peak headroom and abrupt sample jumps. The actual adapter is tested after
FIR downsampling at every oversampling mode. These synthetic tests do not
prove the original DI sounds good; repeat the reported listening test with
the same input and settings. External cabinet IRs, host gain or later
effects can still exceed full scale.

## Guitar voicing revision 0.2.1

The previous guitar paths still used the same shaper for all stages in an
amp and similar gain/coupling and power-stage parameters between models.
This listening candidate adds independently voiced per-stage filters,
saturation knees and biases, and three smooth nonlinear shapes. The main
tone stack moves between stages for some clean/low-wattage voicings; the
fixed pre/post focus and bright-cap approximation are model-specific.
Power-stage knee, supply sag amount and time constants vary by model.

| Model | Intended character (not measured hardware fidelity) |
| --- | --- |
| Fullerton Clean | early tone stack, clear headroom and bright attack |
| British Crunch | broad mids and gradual asymmetric breakup |
| Southwest Lead | fuller low end, scooped mids, darker softer saturation |
| Essex Chime | bright upper mids, post-gain treble cut |
| Tweed Blues | loose low mids, early power breakup |
| Meridian High Gain | tight filtered lows, aggressive upper mids, stiff power |
| Citrus Roar | dark thick low-mid drive |
| Citrus Terror | raw small-amp breakup with interstage tilt |
| Regent 800 | cutting upper mids, tight punch |
| Solar Monolith | extended low end and relatively clean headroom |
| Eclipse Drone | dark, saturated sustained low-mid sound |
| Emerald Ratrod Deluxe | clean front stage, diode-like middle and tube recovery |

Guitar input now includes a fixed internal DI reference pad (~6–7 dB).
Input Trim is an optional smoothed pre-DSP level control in dB, shared
across stereo channels and applied before oversampling. At default 0 dB
the bass DSP path is unchanged. No AGC or output limiter is added.
The original clean DI sample and exact graph settings were not provided;
a hot source or a later IR, trim or host output gain can still cause
full-scale overruns. To locate clipping, compare input, Amp output
(Cabinet bypassed) and Cabinet output with host gain at unity.
Test new WAP version 0.2.1 explicitly.

Regression tests quantify gain-independent spectral and harmonic differences
between similar guitar models and run hot-signal gain sweeps after actual
WAP oversampling including maximum Input Trim. These are engineering
acceptance checks, not subjective sound approval.

## Original Wyldtone bass voicings

These are deliberately different DSP paths, not renamed guitar amps or
measured replicas of branded hardware. A complementary low/high split
preserves the un-clipped low band in the preamp. The reunited signal feeds
bass-specific active EQ and model-specific power-stage headroom and sag.
At extreme EQ/Master settings the power stage can still saturate the lows.

| Model | Inspiration / character | Split | EQ centers (bass / mid / treble) |
| --- | --- | ---: | --- |
| Heritage 300 | classic valve bass, warm upper harmonics, softer power knee | 90 Hz | 80 / 450 / 3500 Hz |
| Solid 800 | clean, punchy solid-state bass, large headroom | 110 Hz | 70 / 800 / 5000 Hz |
| Nordic Drive | modern metal bass, saturated upper band, clean foundation | 180 Hz | 90 / 1000 / 4200 Hz |

Bass voicings use the existing Gain, Volume, Bass, Mid, Treble, Presence,
Sag, Master and Oversampling parameters. Cut, Tone and Feedback remain
model-specific guitar controls. Start with low monitoring volume.
Suggested listening starting points (not approved presets): Heritage Gain
0.45 / Master 0.55 / 2x; Solid Gain 0.20 / Master 0.60 / 2x; Nordic Gain
0.75 / Master 0.55 / 4x. Adjust Volume to match loudness. Test direct
bass and with a suitable bass cabinet IR. All three are still listening
candidates; test an active bass, low B and E, chords, and palm-muted notes.

Native regressions measure B0/E1-range fundamentals, clean THD, high-gain
harmonics, low-band retention with a simultaneous upper-band tone and EQ
effect. All 15 choices enter the existing multi-rate/OS stability tests.

Cabinet IR loading, mic simulation and post-amp effects are intentionally
not included: chain Wyldtone's existing **IR Loader** after the Amp.

## Build & test

This example uses the public SDK's **C/C++ builder**; it does not need JUCE.
The current public SDK `main` includes the required mixed C99/C++ compilation
through Emscripten and license notice packaging.

### Native Windows build for Wyldtone Cloud

With updated sibling checkouts of `wyldtone-dsp-examples` and
`wyldtone-plugin-sdk` and an activated Rust/MSVC/Emscripten environment:

```powershell
cd C:\danger\rust\wyldtone-plugin-sdk
git pull --ff-only

cd C:\danger\rust\wyldtone-dsp-examples
git pull --ff-only
powershell -ExecutionPolicy Bypass -File .\scripts\build-cloud-amp.ps1
```

The script compiles and validates **Amp Collection v0.2.1**, verifies the
MIT and Apache-2.0 license texts **byte-for-byte inside the WAP**, checks
the WAP manifest and prints a SHA-256 digest. It creates
`artifacts/Amp-Collection.wap`.

Upload that file via **Django Admin -> Library -> Plugin Versions ->
WAP hochladen**. Review the resulting draft Plugin/Version, then explicitly
approve the version and the plugin. The plugin stays independent of
Wyldtone Essentials and appears as **one Cloud effect containing 12 amp
models**, not 12 separate catalog entries. Do not include it in the Wyldtone Installer until listening acceptance.

### Linux/Docker SDK build

For CI or Linux development, mount the examples project from the
sibling `wyldtone-plugin-sdk` repo to `/workspace/projects` using
`compose.override.yaml`:

```yaml
services:
  sdk:
    volumes:
      - ../wyldtone-dsp-examples/plugins:/workspace/projects
```

Then run:

```bash
./wyldtone build projects/0xFXAmpCollection/plugin.config.json
./wyldtone validate projects/0xFXAmpCollection/build/wyldtone/Amp-Collection.wap
```

The generated WAP must contain `plugin.wasm`, `manifest.json`,
`licenses/0xFX-MIT.txt` and `licenses/Wyldtone-Apache-2.0.txt`. To verify
with system unzip: `unzip -l <file.wap>`.

**Audio acceptance tests:** run clean and distorted bass/guitar signals at
44.1/48/96/176.4/192 kHz, test mono/true stereo isolation, change models while audio
plays (no clicks or NaN/Inf), confirm all twelve Choice labels and parameter
save/restore, verify model CPU cost, and compare against standalone 0xFX
using cabinet bypass. These live listening/CPU tests remain necessary even
after a successful WASM build. A NAM A2 model is not directly comparable to
these algorithmic amplifier models.

## License and attribution

- **Upstream 0xFX amp DSP and derived header:** MIT, Copyright (c) 2026
  Dan Michael. Full text: [licenses/0xFX-MIT.txt](licenses/0xFX-MIT.txt).
- **Wyldtone WAP adapter (`plugin.cpp`):** Apache License 2.0,
  Copyright 2026 Wyldtone contributors.
  Full text: [licenses/Wyldtone-Apache-2.0.txt](licenses/Wyldtone-Apache-2.0.txt).

The combined distributed plugin contains both MIT and Apache-2.0 code,
hence manifest SPDX expression `Apache-2.0 AND MIT`. The full texts
must be shipped **inside each WAP**, not just as a repository link or
as prose in `description`. No 0xFX GUI or third-party impulse responses
are vendored. Check all assets separately before extending the package.

This is independent of Wyldtone's future paid plugin entitlements
(`licensing` / DRM), which are not active in this WAP.
