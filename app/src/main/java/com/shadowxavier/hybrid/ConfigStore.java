package com.shadowxavier.hybrid;

import android.content.Context;
import android.content.SharedPreferences;
import java.io.File;
import java.io.FileOutputStream;

/** Saves and loads HybridConfig, and writes hybrid_config.json for the native side. */
public class ConfigStore {
    private final SharedPreferences p;
    private final Context ctx;

    public ConfigStore(Context c) { ctx = c; p = c.getSharedPreferences("hybrid_config", Context.MODE_PRIVATE); }

    public HybridConfig load() {
        HybridConfig c = new HybridConfig();
        c.cpuBackend = p.getString("cpuBackend", c.cpuBackend);
        c.fexMultiblock = p.getBoolean("fexMultiblock", c.fexMultiblock);
        c.fexX87Reduced = p.getBoolean("fexX87Reduced", c.fexX87Reduced);
        c.tsoMode = p.getString("tsoMode", c.tsoMode);
        c.bigCoresOnly = p.getBoolean("bigCoresOnly", c.bigCoresOnly);
        c.renderScale = p.getInt("renderScale", c.renderScale);
        c.fpsCap = p.getInt("fpsCap", c.fpsCap);
        c.vsync = p.getBoolean("vsync", c.vsync);
        c.framesQueued = p.getInt("framesQueued", c.framesQueued);
        c.anisotropic = p.getInt("anisotropic", c.anisotropic);
        c.shaderCache = p.getBoolean("shaderCache", c.shaderCache);
        c.gpuDriver = p.getString("gpuDriver", c.gpuDriver);
        c.customDriverPath = p.getString("customDriverPath", c.customDriverPath);
        c.sustainedPerformance = p.getBoolean("sustainedPerformance", c.sustainedPerformance);
        c.keepScreenOn = p.getBoolean("keepScreenOn", c.keepScreenOn);
        c.clamp();
        return c;
    }

    public void save(HybridConfig c) {
        c.clamp();
        p.edit()
            .putString("cpuBackend", c.cpuBackend).putBoolean("fexMultiblock", c.fexMultiblock)
            .putBoolean("fexX87Reduced", c.fexX87Reduced).putString("tsoMode", c.tsoMode)
            .putBoolean("bigCoresOnly", c.bigCoresOnly).putInt("renderScale", c.renderScale)
            .putInt("fpsCap", c.fpsCap).putBoolean("vsync", c.vsync).putInt("framesQueued", c.framesQueued)
            .putInt("anisotropic", c.anisotropic).putBoolean("shaderCache", c.shaderCache)
            .putString("gpuDriver", c.gpuDriver).putString("customDriverPath", c.customDriverPath)
            .putBoolean("sustainedPerformance", c.sustainedPerformance).putBoolean("keepScreenOn", c.keepScreenOn)
            .apply();
    }

    public File writeJson(HybridConfig c) throws Exception {
        File f = new File(ctx.getFilesDir(), "hybrid_config.json");
        try (FileOutputStream o = new FileOutputStream(f)) { o.write(c.toJson().getBytes("UTF-8")); }
        return f;
    }
}
