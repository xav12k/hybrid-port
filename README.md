# WWE 2K19 Android (hybrid port)

Made by Shadow Xavier. Work in progress, nothing runs yet.

This project is trying to run the real PC version of WWE 2K19 on an Android phone.
No game files are changed and none are included in the app. You must copy your own,
legally bought, clean copy of the game folder (from a Steam install) to your phone.
Steam itself cannot run on Android.

## How it works

There are four main parts:

1. **CPU translation (FEX):** the game is written for Intel/AMD (x86-64) PCs, and phones use ARM chips. FEX translates the game's code to ARM while it runs.
2. **Our own Windows layer:** the game expects Windows functions for files, threads, memory, sound and network. We write these from scratch on top of Android. No Windows code is copied. A fake Steam library answers the game's Steam calls.
3. **Graphics (DXVK):** the game draws with DirectX 11. DXVK, an open-source project, converts that to Vulkan, which the phone's GPU understands.
4. **Android app:** a launcher where you pick the game folder and export logs. The game runs in landscape through SDL.

## How we develop it

Every fix is a "stage" script in `stages/`. It builds and tests the code in a GitHub Codespace.
Builds of the APK only start when you press the button in the **Actions** tab.
We test on the phone, export the logs, and find the next problem in them, such as a missing
Windows function or a crash. Then we fix that.

## Progress

- [x] Windows layer starts (time functions) and passes its test
- [x] Launcher skeleton (folder picker, log export)
- [x] Stage script to fetch FEX and DXVK (not tested yet)
- [x] Loader maps a Windows program, connects its imports to the layer and runs it (tested on a tiny test program)
- [x] Launcher settings page (presets, render scale, FPS cap, frames queued, shader cache, CPU backend, driver) and game folder check (logic tested; Android screens not built yet)
- [x] Run FEX on the phone (tested: x86-64 code ran correctly on a real phone)
- [x] Own runner on FEX: a Windows program runs on the phone through FEX + our Windows layer (tested)
- [x] Windows layer basics on the phone: files, memory, heap, TLS, locks, console (tested)
- [x] Threads, events, waits, text conversion, GetProcAddress on the phone (tested)
- [x] Game dlls load from the game folder, Windows thread info block (TEB/PEB) on the phone (tested)
- [x] C runtime, locks, floating-point calls on the phone (6 tests pass)
- [x] Real Windows exceptions (try/except/finally, C++ throw support) on the phone; DXVK creates a Direct3D 11 device on the phone GPU (Turnip driver) (tested)
- [x] Android Vulkan loader + Turnip via libadrenotools works on the phone (real surface/swapchain support available) (tested)
- [x] Android app (APK) runs the runner in-process; a Direct3D 11 swapchain presents live frames on the app window with the Turnip GPU driver (tested on a phone)
- [x] Real drawing: hand-made Shader Model 4 vertex/pixel shaders and a coloured triangle through DXVK on the phone GPU (tested on a phone)
- [ ] Get the game to start
- [ ] Menu, touch controls, custom GPU drivers, speed

## Stages

| Stage | What it does |
|-------|--------------|
| 1 | Build the Windows layer and run its test (`stages/stage01_winlayer.sh`) |
| 2 | Download FEX and DXVK sources (`stages/stage02_fetch_deps.sh`) |
| 3 | Build the loader and run a tiny test program through it (`stages/stage03_loader.sh`) |
| 4a | Test the settings and folder-check logic (`stages/stage04_launcher_logic.sh`) |
| 4b+ | FEX on Android, DXVK, SDL window, Start button |

## Tools

`tools/dump_imports.py game.exe` lists every Windows function a program needs.

## Thanks

See `THIRD_PARTY_NOTICES.md`. Thanks to K1rAQu (CyPort-Android) for the driver-loading and upscaler ideas.

## Important

- You need your own legally bought copy of WWE 2K19. Files from cracked or modified copies are not supported.
- WWE 2K19 and all related names belong to their owners. This project is not affiliated with them.
- DXVK and FEX are open-source projects with their own licenses.
