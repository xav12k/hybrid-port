package com.shadowxavier.hybrid;

import android.app.Activity;
import android.app.AlertDialog;
import android.os.Bundle;
import android.view.View;
import android.widget.*;

/** Settings page. Plain code, no layout files. Every option has a one-line help text. */
public class SettingsActivity extends Activity {
    private ConfigStore store;
    private HybridConfig cfg;
    private LinearLayout box;

    @Override protected void onCreate(Bundle b) {
        super.onCreate(b);
        store = new ConfigStore(this);
        cfg = store.load();
        ScrollView sv = new ScrollView(this);
        box = new LinearLayout(this);
        box.setOrientation(LinearLayout.VERTICAL);
        box.setPadding(48, 48, 48, 96);
        sv.addView(box);
        setContentView(sv);
        build();
    }

    private void build() {
        box.removeAllViews();
        header("Presets");
        LinearLayout row = new LinearLayout(this);
        for (String name : HybridConfig.PRESETS) {
            Button bt = new Button(this); bt.setText(name);
            bt.setOnClickListener(v -> { cfg.applyPreset(name); store.save(cfg); build(); });
            row.addView(bt);
        }
        box.addView(row);

        header("Performance");
        choice("CPU backend", "FEXCore JIT translates while you play. ARM64 AOT (translates before) is coming later.",
            new String[]{"FEXCore JIT", "ARM64 AOT (coming later)"}, cfg.cpuBackend.equals("fex_jit") ? 0 : 1,
            i -> { if (i == 1) toast("AOT is not ready yet. Using FEXCore JIT."); cfg.cpuBackend = "fex_jit"; });
        toggle("Multiblock translation", "Translates bigger code chunks at once. Fewer stutters. Keep on.", cfg.fexMultiblock, v -> cfg.fexMultiblock = v);
        toggle("Faster float math (x87 reduced)", "A bit faster on old-style math. Turn off if physics looks wrong.", cfg.fexX87Reduced, v -> cfg.fexX87Reduced = v);
        choice("Memory ordering", "Fast is quicker but can crash some games. Use Safe first.",
            new String[]{"Safe", "Fast (risky)"}, cfg.tsoMode.equals("safe") ? 0 : 1, i -> cfg.tsoMode = i == 0 ? "safe" : "fast");
        toggle("Use big CPU cores only", "Keeps game threads on the fastest cores.", cfg.bigCoresOnly, v -> cfg.bigCoresOnly = v);
        toggle("Sustained performance", "Stops the phone slowing down as it heats up.", cfg.sustainedPerformance, v -> cfg.sustainedPerformance = v);
        toggle("Keep screen on", "Screen will not sleep during a match.", cfg.keepScreenOn, v -> cfg.keepScreenOn = v);

        header("Graphics");
        final int[] scales = {50, 60, 75, 90, 100};
        choice("Render scale", "Lower = more FPS. 75% is a good start.", new String[]{"50%", "60%", "75%", "90%", "100%"},
            indexOf(scales, cfg.renderScale), i -> cfg.renderScale = scales[i]);
        final int[] fps = {30, 45, 60, 90, 120};
        choice("FPS cap", "A steady 30 or 60 feels smoother than a jumping number.", new String[]{"30", "45", "60", "90", "120"},
            indexOf(fps, cfg.fpsCap), i -> cfg.fpsCap = fps[i]);
        toggle("VSync", "Removes tearing but can lower FPS.", cfg.vsync, v -> cfg.vsync = v);
        final int[] fq = {1, 2, 3};
        choice("Frames queued", "1 = less delay, 3 = smoother. 2 is balanced.", new String[]{"1", "2", "3"},
            indexOf(fq, cfg.framesQueued), i -> cfg.framesQueued = fq[i]);
        final int[] af = {0, 2, 4, 8, 16};
        choice("Anisotropic filtering", "Sharper floors and ring ropes at an angle. Costs some FPS.",
            new String[]{"Game default", "2x", "4x", "8x", "16x"}, indexOf(af, cfg.anisotropic), i -> cfg.anisotropic = af[i]);
        toggle("Shader cache", "Saves compiled shaders so the second run has far less stutter. Keep on.", cfg.shaderCache, v -> cfg.shaderCache = v);

        header("Driver");
        choice("GPU driver", "System driver is safest. A custom Turnip driver can fix crashes and add speed on Adreno.",
            new String[]{"System", "Custom (pick file later)"}, cfg.gpuDriver.equals("system") ? 0 : 1,
            i -> { cfg.gpuDriver = "system"; if (i == 1) toast("Custom driver loading comes in a later stage."); });
    }

    private interface IntSet { void set(int i); }
    private interface BoolSet { void set(boolean v); }

    private void header(String t) {
        TextView h = new TextView(this); h.setText(t); h.setTextSize(20); h.setPadding(0, 40, 0, 8); box.addView(h);
    }
    private void help(String t) {
        TextView h = new TextView(this); h.setText(t); h.setTextSize(12); box.addView(h);
    }
    private void toggle(String name, String info, boolean on, BoolSet set) {
        Switch s = new Switch(this); s.setText(name); s.setChecked(on);
        s.setOnCheckedChangeListener((v, c) -> { set.set(c); store.save(cfg); });
        box.addView(s); help(info);
    }
    private void choice(String name, String info, String[] items, int sel, IntSet set) {
        TextView l = new TextView(this); l.setText(name); l.setPadding(0, 16, 0, 0); box.addView(l);
        Spinner sp = new Spinner(this);
        sp.setAdapter(new ArrayAdapter<>(this, android.R.layout.simple_spinner_dropdown_item, items));
        sp.setSelection(Math.max(0, sel), false);
        sp.setOnItemSelectedListener(new AdapterView.OnItemSelectedListener() {
            @Override public void onItemSelected(AdapterView<?> p, View v, int i, long id) { set.set(i); store.save(cfg); }
            @Override public void onNothingSelected(AdapterView<?> p) {}
        });
        box.addView(sp); help(info);
    }
    private int indexOf(int[] a, int v) { for (int i = 0; i < a.length; i++) if (a[i] == v) return i; return 0; }
    private void toast(String s) { Toast.makeText(this, s, Toast.LENGTH_SHORT).show(); }
}
