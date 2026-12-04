package com.shadowxavier.hybrid;

import java.util.LinkedHashMap;
import java.util.Map;

/**
 * All launcher settings in one place. Pure Java (no Android classes) so it can be tested on a PC.
 * toJson() is what the native side (FEX + DXVK + SDL) reads at start.
 */
public class HybridConfig {
    // CPU
    public String cpuBackend = "fex_jit";       // fex_jit now, arm64_aot later
    public boolean fexMultiblock = true;        // translate bigger chunks at once: fewer stutters
    public boolean fexX87Reduced = false;       // faster old-style float math, tiny accuracy loss
    public String tsoMode = "safe";             // safe, or fast (quicker, can crash some games)
    public boolean bigCoresOnly = true;         // keep game threads on the fast CPU cores
    // Graphics
    public int renderScale = 75;                // percent of screen resolution: 50..100
    public int fpsCap = 60;                     // 30, 45, 60, 90, 120
    public boolean vsync = false;
    public int framesQueued = 2;                // 1 = less lag, 3 = smoother
    public int anisotropic = 0;                 // 0 = game default, 2, 4, 8, 16
    public boolean shaderCache = true;          // save compiled shaders so later runs do not stutter
    public String gpuDriver = "system";         // system, or custom (Turnip file)
    public String customDriverPath = "";
    // Phone
    public boolean sustainedPerformance = true; // stops the phone slowing itself down as it heats up
    public boolean keepScreenOn = true;

    public static final String[] PRESETS = {"Battery", "Balanced", "Performance"};

    public void applyPreset(String name) {
        switch (name) {
            case "Battery":
                renderScale = 60; fpsCap = 30; framesQueued = 2; anisotropic = 0; fexX87Reduced = true;
                tsoMode = "safe"; break;
            case "Performance":
                renderScale = 75; fpsCap = 60; framesQueued = 1; anisotropic = 0; fexX87Reduced = true;
                fexMultiblock = true; bigCoresOnly = true; break;
            default: // Balanced
                renderScale = 75; fpsCap = 60; framesQueued = 2; anisotropic = 0; fexX87Reduced = false;
                fexMultiblock = true; bigCoresOnly = true; tsoMode = "safe";
        }
    }

    /** Keep every value inside a safe range, so a bad setting cannot break the launch. */
    public void clamp() {
        renderScale = Math.max(40, Math.min(100, renderScale));
        if (fpsCap != 30 && fpsCap != 45 && fpsCap != 60 && fpsCap != 90 && fpsCap != 120) fpsCap = 60;
        framesQueued = Math.max(1, Math.min(3, framesQueued));
        if (anisotropic != 0 && anisotropic != 2 && anisotropic != 4 && anisotropic != 8 && anisotropic != 16) anisotropic = 0;
        if (!cpuBackend.equals("fex_jit") && !cpuBackend.equals("arm64_aot")) cpuBackend = "fex_jit";
        if (!tsoMode.equals("safe") && !tsoMode.equals("fast")) tsoMode = "safe";
        if (!gpuDriver.equals("system") && !gpuDriver.equals("custom")) gpuDriver = "system";
        if (gpuDriver.equals("custom") && customDriverPath.isEmpty()) gpuDriver = "system";
    }

    public String toJson() {
        clamp();
        Map<String, Object> m = new LinkedHashMap<>();
        m.put("cpu_backend", cpuBackend);
        m.put("fex_multiblock", fexMultiblock);
        m.put("fex_x87_reduced", fexX87Reduced);
        m.put("tso_mode", tsoMode);
        m.put("big_cores_only", bigCoresOnly);
        m.put("render_scale", renderScale);
        m.put("fps_cap", fpsCap);
        m.put("vsync", vsync);
        m.put("frames_queued", framesQueued);
        m.put("anisotropic", anisotropic);
        m.put("shader_cache", shaderCache);
        m.put("gpu_driver", gpuDriver);
        m.put("custom_driver_path", customDriverPath);
        m.put("sustained_performance", sustainedPerformance);
        m.put("keep_screen_on", keepScreenOn);
        StringBuilder sb = new StringBuilder("{\n");
        int i = 0;
        for (Map.Entry<String, Object> e : m.entrySet()) {
            sb.append("  \"").append(e.getKey()).append("\": ");
            Object v = e.getValue();
            if (v instanceof String) sb.append('"').append(((String) v).replace("\\", "\\\\").replace("\"", "\\\"")).append('"');
            else sb.append(v);
            sb.append(++i < m.size() ? ",\n" : "\n");
        }
        return sb.append("}\n").toString();
    }
}
