# Wyldtone DSP Examples

A collection of real DSP effects built for the public [Wyldtone Plugin SDK](https://github.com/wyldtone/wyldtone-plugin-sdk). These are **standalone plugin projects**, not part of the proprietary Wyldtone Audio Engine. You can study, fork and build them using the SDK alone.

## Projects

| Category | Example projects |
| --- | --- |
| Drive | ModernDistortion, VintageFuzz, WarmDrive |
| Dynamics | SmoothExpander, StudioCompressor, StudioGate, WyldtoneNoiseReduction |
| EQ / Filter | StudioEQ |
| Modulation | ClassicPhaser, EnvelopeWah, OpticalTremolo, StereoChorus, StereoFlanger |
| Pitch | AnalogOctaver, PolyOctaver, PolyOctaverLive, PolyOctaverStudio |
| Reverb | StudioReverb |
| Delay | TapeDelay |
| Utility | VolumeSwell |

All 21 example configurations declare an SDK-recognized category.

The new [Amp Collection](plugins/0xFXAmpCollection/README.md) (powered by 0xFX DSP) includes
all 12 MIT-licensed classic algorithmic 0xFX amp models in one Choice-driven
WAP with an Apache-2.0 Wyldtone adapter and **both full license notices
included inside the WAP package**. The 20 original Wyldtone effects remain
available alongside it. The helper sources shared by several examples are in `plugins/wyldtone_fx_common/`; retain this directory layout when building.

## Build

Install Docker and clone both repositories next to one another:

```bash
git clone https://github.com/wyldtone/wyldtone-plugin-sdk.git
git clone https://github.com/wyldtone/wyldtone-dsp-examples.git
cd wyldtone-plugin-sdk
```

Create a local `compose.override.yaml` inside the SDK checkout:

```yaml
services:
  sdk:
    volumes:
      - ../wyldtone-dsp-examples/plugins:/workspace/projects
```

Build and validate an effect, for example:

```bash
./wyldtone build projects/StudioEQ/plugin.config.json
./wyldtone validate projects/StudioEQ/build/wyldtone/Studio-EQ.wap
```

The Cloud release inventory and bundled license notices are checked on pull requests. The full 21-effect SDK build and runtime validation is available through the manual `DSP examples - SDK build and validation` GitHub Actions workflow. Build and validate affected plugins locally before publishing. See `CONTRIBUTING.md` to submit changes.

## Additional effects for Wyldtone Cloud

The first Cloud batch includes **eight independently installable plugins**
not bundled with the Windows Installer. Their exact identities are listed in
[`catalog/cloud-effects.json`](catalog/cloud-effects.json):

- Classic Analog Octaver
- Classic Multi-Stage Phaser
- Expressive Envelope Wah
- Optical / Harmonic Tremolo
- Smooth Downward Expander
- Stereo Jet Flanger
- Studio EQ
- Volume Pedal / Auto Swell

The original `PolyOctaver` and lower-latency `PolyOctaverLive` variants
are intentionally **not** included by default. The official Essentials
already include Poly Octaver Studio. The 0xFX Amp Collection is built and reviewed separately, with the original
0xFX MIT notice and Wyldtone Apache-2.0 notice embedded verbatim.
See [Amp Collection Cloud publication](plugins/0xFXAmpCollection/README.md#native-windows-build-for-wyldtone-cloud).

Each new Cloud WAP carries English catalog metadata and its complete Apache
2.0 license text/attribution. Existing Plugin IDs remain unchanged, and
generated binaries are not committed.

On a Windows developer workstation with Rust and Emscripten already active:

```powershell
cd C:\danger\rust\wyldtone-dsp-examples
git pull --ff-only
.\scripts\build-cloud-effects.ps1
python .\scripts\check_cloud_release.py --archive .\artifacts\Wyldtone-Extra-Effects.zip
```

Upload the ZIP through Django Admin's reviewed **WAP batch import**, then
explicitly approve the staged plugins. See [Cloud publication
instructions](docs/cloud-publishing.md).

## License

The original Wyldtone DSP examples are provided under the [Apache License, Version 2.0](LICENSE). The license permits commercial derivatives subject to its conditions; consult the accompanying [NOTICE](NOTICE). Review third-party dependencies separately before distributing compiled binaries.
