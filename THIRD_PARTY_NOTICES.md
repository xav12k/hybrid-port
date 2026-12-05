# Third-party notices

Credit for ideas and code used in this project. Each component keeps its own license.

| Component | Used for | License |
|-----------|----------|---------|
| [Box64](https://github.com/ptitSeb/box64) | x86-64 to ARM64 CPU translation (under test) | MIT |
| [FEX](https://github.com/FEX-Emu/FEX) | x86-64 to ARM64 CPU translation (under test) | MIT |
| [DXVK](https://github.com/doitsujin/dxvk) | DirectX 11 to Vulkan | zlib |
| [CyPort-Android](https://github.com/K1rAQu/CyPort-Android) by K1rAQu | Planned: custom Vulkan driver loading, upscalers (FSR 1, GSR), launcher and overlay ideas | MIT (own code) |
| LSFG frame generation engine, from CyPort-Android (credited there to Bannerlator, lsfg-vk, Winlator, WinNative, Eden) | Planned: optional frame generation. Needs the user's own `Lossless.dll` from their own Lossless Scaling purchase; it is never included. | GPL-3.0. If shipped in the APK, this project must follow GPL-3.0 for it and publish source. |

When code from CyPort-Android is added, the original copyright and MIT license notice will be kept
with those files.

| [Mesa Turnip](https://gitlab.freedesktop.org/mesa/mesa) (build packaged by [K11MCH1/AdrenoToolsDrivers](https://github.com/K11MCH1/AdrenoToolsDrivers)) | Open-source Vulkan driver for Adreno GPUs, downloaded at build time | MIT |
| [libadrenotools](https://github.com/bylaws/libadrenotools) + [liblinkernsbypass](https://github.com/bylaws/liblinkernsbypass) (Billy Laws) | Lets the phone Vulkan loader use a custom Adreno driver | BSD-2-Clause |
