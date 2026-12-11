# Warm Analog Drive and Modern Amp Distortion v0.2.0

This release intentionally changes both transfer curves. Existing v0.1.1
WAPs remain valid, and version-pinned presets should keep their original WAP
until the user explicitly changes the preset. The existing six parameter IDs,
ranges and positions are retained. The seventh parameter is the discrete
`oversampling` choice (0 = Off/1x, 1 = 2x, 2 = 4x, default 2).

Warm Analog Drive uses a soft asymmetric tanh stage with a larger input-gain
range and fixed gain-dependent output scaling. Modern Amp Distortion uses a
soft first gain stage, followed by a second stage that progressively blends
soft and hard clipping. This is designed to provide stronger nonlinear
distortion at normal DI levels, not simply higher output volume. Gain, mix,
level and shaping controls are smoothed over a 5 ms time constant. Tightness,
tone and body still shape the spectrum. Output Level remains independently
adjustable; scaling is not a brickwall limiter or automatic gain control.

## Oversampling and alignment

Both effects reuse the Wyldtone-authored half-band FIR from Amp Collection
(63 taps, and an additional 61-tap stage for 4x). 4x is the factory default.
All three modes deliberately report 46 host frames (0.958 ms at 48 kHz).
The 1x and 2x modes add 46 and 15 frames of padding respectively; this keeps
the dry/wet blend and host parallel compensation stable during changes.
Only the nonlinear stages are oversampled. The old and new filter paths
crossfade for 256 host frames. All buffers are fixed-size; no allocation or
I/O is introduced into processing. Tone filters still have their ordinary
frequency-dependent phase response; delay compensation does not remove that.

Vintage Dynamic Fuzz and Amp Collection retain their existing DSP and version.

## Validation

Run `sh plugins/wyldtone_fx_common/tests/run-drive-native.sh`.
The native tests exercise both real plugin implementations and the shared
parameter ABI, measured FIR impulse alignment, folded spectral residual,
low-to-high drive response, stereo isolation, block continuity, dry delay,
hot input at 44.1/48/96 kHz, NaN recovery and oversampling changes.

At 48 kHz, a 375 Hz sine with peak amplitude 0.05 (about -29 dBFS RMS),
4x oversampling and default Level/Mix gave the following RMS residual relative
to the fundamental, after removing DC and the fundamental:

| Plugin | Gain 0% | Gain 50% | Gain 100% |
| --- | ---: | ---: | ---: |
| Warm Analog Drive | 0.3% | 7.4% | 37.2% |
| Modern Amp Distortion | 0.3% | 27.9% | 43.6% |

These are objective nonlinear-response measurements, not sound-quality or
perceptual ratings. Verify WAP builds with the SDK validator and perform
level-matched listening and real-time WASM CPU tests before publishing.
Do not include third-party DI recordings in the repository or WAPs.
