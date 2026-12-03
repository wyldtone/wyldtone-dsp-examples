# Publish additional Wyldtone effects in the Cloud

This first release contains eight individually installable plugins that are **not** included in the Windows Essentials Installer. Their exact identities are listed in `catalog/cloud-effects.json`.

| Plugin | Version | Category |
|---|---:|---|
| Classic Analog Octaver | 0.2.2 | Pitch |
| Classic Multi-Stage Phaser | 0.2.0 | Modulation |
| Expressive Envelope Wah | 0.2.0 | Modulation |
| Optical / Harmonic Tremolo | 0.2.0 | Modulation |
| Smooth Downward Expander | 0.1.0 | Dynamics |
| Stereo Jet Flanger | 0.2.0 | Modulation |
| Studio EQ | 0.1.0 | EQ / Filter |
| Volume Pedal / Auto Swell | 0.2.0 | Utility |

The original Polyphonic Octaver and Poly Octaver Live are deliberately held back; the Installer already includes Poly Octaver Studio. The 0xFX Amp Collection is handled separately, with explicit MIT/Apache-2.0 license verification and one-by-one WAP publication. See `plugins/0xFXAmpCollection/README.md`.

Every selected WAP carries English description metadata and the full Apache-2.0 license text with attribution. Plugin identities and parameter IDs are unchanged. Generated binaries must never be committed.

## Windows build (Rust + MSVC + Emscripten; no Docker)

Update the SDK and DSP Examples checkouts in `C:\danger\rust` first. In PowerShell:

```powershell
cd C:\danger\rust\wyldtone-plugin-sdk
git pull --ff-only
cd C:\danger\rust\wyldtone-dsp-examples
git pull --ff-only
python .\scripts\check_cloud_release.py
powershell -ExecutionPolicy Bypass -File .\scripts\build-cloud-effects.ps1
python .\scripts\check_cloud_release.py --archive .\artifacts\Wyldtone-Extra-Effects.zip
```

This generates `artifacts/Wyldtone-Extra-Effects.zip` containing **index.json and exactly eight WAPs at ZIP root**. The build revalidates WAPs and writes their precise versions and SHA-256 values into index.json. No personal data or signing keys are included.

## Deploy the companion Cloud batch-import PR

After the Cloud PR is reviewed, passes CI, and is merged:

```bash
cd /opt/wyldtone-cloud
git pull --ff-only
sudo docker compose -f compose.prod.yaml build api
sudo docker compose -f compose.prod.yaml up -d api
```

No new Cloud database migration is needed.

## Import, review, approve

1. Open `https://cloud.wyldtone.com/admin/library/pluginversion/`.
2. Click **WAP ZIP gesammelt importieren** and upload the new ZIP.
3. Review the eight imported `PluginVersion` records: they are still Draft and not public.
4. Select only the eight new versions, choose **Geprüfte WAP-Versionen und Plugins gesammelt freigeben**, and confirm.
5. The Cloud revalidates the stored WAP bytes, version, SHA-256, license notices and moderation restrictions, then publishes those versions and their parent plugins in one transaction.
6. Reload `https://cloud.wyldtone.com/library/`. All eight appear as **separate Plugin cards**, with the creator name `Wyldtone` when uploaded by the operator's branded account.

The original single-WAP upload route remains supported. A duplicate upload of this identical ZIP reuses already-staged versions; a conflicting or malformed archive aborts the entire import.

## Amp Collection (separate WAP, separate review)

The 0xFX-powered Amp Collection is one plugin with 12 amp-model choices. It is not part of the Essentials pack or this eight-effect ZIP. Its third-party upstream MIT license and Wyldtone adapter Apache-2.0 license are explicitly embedded in the binary. Follow `plugins/0xFXAmpCollection/README.md` to build `artifacts/Amp-Collection.wap`, verify both notices, upload it individually under Django Admin -> Plugin versions -> WAP hochladen, and approve the new draft Plugin and PluginVersion. No additional ZIP or database migration is needed.

## Smoke checks

- The Essentials pack remains at 14 and is not modified.
- All eight additional plugins show correct versions, descriptions and categories.
- Browser WAP download still requires login; in Wyldtone, installing a plugin hot-reloads it into the plugin library.
- The plugin detail displays the included Apache-2.0 license notice.
- The ZIP contains neither older Poly Octaver variants nor 0xFX Amp Collection; publish the Amp separately.
