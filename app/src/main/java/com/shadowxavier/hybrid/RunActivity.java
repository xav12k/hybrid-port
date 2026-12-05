package com.shadowxavier.hybrid;

import android.app.Activity;
import android.os.Bundle;
import android.os.Process;
import android.view.SurfaceHolder;
import android.view.SurfaceView;
import android.widget.FrameLayout;
import android.widget.ScrollView;
import android.widget.TextView;

import java.io.*;
import java.util.zip.ZipEntry;
import java.util.zip.ZipInputStream;

/** Runs one test program in its own process (see the manifest) and shows its log. */
public class RunActivity extends Activity implements SurfaceHolder.Callback {
    private TextView log;
    private Surface0 holder = new Surface0();
    private static final class Surface0 { volatile android.view.Surface s; }
    private String exe;
    private boolean started;

    @Override protected void onCreate(Bundle b) {
        super.onCreate(b);
        final File crash = new File(getFilesDir(), "hybrid-test/crash.txt");
        crash.getParentFile().mkdirs(); crash.delete();
        Thread.setDefaultUncaughtExceptionHandler((t, e) -> {
            try (PrintWriter w = new PrintWriter(new FileWriter(crash))) { e.printStackTrace(w); } catch (IOException ignored) {}
            Process.killProcess(Process.myPid());
        });
        exe = getIntent().getStringExtra("exe"); final boolean hide = getIntent().getBooleanExtra("hidelog", false);
        if (exe == null) exe = "hello_d3d11_clear.exe";
        FrameLayout root = new FrameLayout(this);
        SurfaceView sv = new SurfaceView(this);
        sv.getHolder().addCallback(this);
        root.addView(sv, new FrameLayout.LayoutParams(-1, -1));
        ScrollView sc = new ScrollView(this);
        log = new TextView(this);
        log.setTextSize(11); log.setTextColor(0xffffffff); log.setBackgroundColor(0xaa000000);
        sc.addView(log);
        if (!hide) root.addView(sc, new FrameLayout.LayoutParams(-1, -1));
        setContentView(root);
        log.setText("Preparing " + exe + " ...\n");
    }

    @Override public void surfaceCreated(SurfaceHolder h) {
        holder.s = h.getSurface();
        if (started) return;
        started = true;
        new Thread(this::work, "hybrid-run").start();
    }
    @Override public void surfaceChanged(SurfaceHolder h, int f, int w, int hh) {}
    @Override public void surfaceDestroyed(SurfaceHolder h) {}

    private void say(String t) { runOnUiThread(() -> log.append(t)); }

    private void work() {
        try {
            File dir = new File(getFilesDir(), "hybrid-test");
            long stamp = getPackageManager().getPackageInfo(getPackageName(), 0).lastUpdateTime;
            File mark = new File(dir, ".stamp");
            if (!mark.exists() || !readAll(mark).trim().equals(String.valueOf(stamp))) {
                say("Unpacking test files ...\n");
                deleteTree(dir); dir.mkdirs();
                try (ZipInputStream z = new ZipInputStream(getAssets().open("hybrid-test.zip"))) {
                    ZipEntry e;
                    byte[] buf = new byte[65536];
                    while ((e = z.getNextEntry()) != null) {
                        File f = new File(dir, e.getName());
                        if (!f.getCanonicalPath().startsWith(dir.getCanonicalPath())) continue;
                        if (e.isDirectory()) { f.mkdirs(); continue; }
                        f.getParentFile().mkdirs();
                        try (OutputStream o = new FileOutputStream(f)) { int n; while ((n = z.read(buf)) > 0) o.write(buf, 0, n); }
                    }
                }
                try (FileWriter w = new FileWriter(mark)) { w.write(String.valueOf(stamp)); }
            }
            String drv = getSharedPreferences("hybrid", MODE_PRIVATE).getString("driver", "auto");
            String soc = android.os.Build.VERSION.SDK_INT >= 31 ? android.os.Build.SOC_MODEL : "";
            if (drv.equals("auto") && new File(getFilesDir(), "drivers/custom/meta.json").exists()) drv = "custom";
            if (drv.equals("auto")) drv = soc.matches("(?i)SM87.*|SM88.*|SM8750.*|SM8735.*") && new File(dir, "turnip8").exists() ? "a8xx" : "a7xx";
            try {
                if (drv.equals("a8xx")) android.system.Os.setenv("HYBRID_TURNIP_DIR", "turnip8", true);
                if (drv.equals("stock")) android.system.Os.setenv("HYBRID_STOCK_DRIVER", "1", true);
                if (drv.equals("custom")) android.system.Os.setenv("HYBRID_TURNIP_DIR", new File(getFilesDir(), "drivers/custom").getAbsolutePath(), true);
            } catch (Exception ignored) {}
            say("Driver: " + drv + " (chip " + soc + ")\n");
            File logf = new File(dir, "run.log");
            say("Running " + exe + " ...\n");
            // The runner replaces this process's output with the log file; a poller below shows it.
            Thread poll = new Thread(() -> {
                long shown = 0;
                while (!Thread.currentThread().isInterrupted()) {
                    try { Thread.sleep(500); } catch (InterruptedException e) { return; }
                    shown = showNew(logf, shown);
                }
            });
            poll.start();
            int rc = NativeRunner.run(dir.getAbsolutePath(), exe, logf.getAbsolutePath(),
                getApplicationInfo().nativeLibraryDir, holder.s, getIntent().getStringExtra("gamedir"));
            poll.interrupt();
            showNew(logf, 0, true);
            say("\n== exit code " + rc + " ==\n");
        } catch (Throwable t) {
            say("\nERROR: " + t + "\n");
        }
    }

    private long showNew(File f, long from) { return showNew(f, from, false); }
    private long showNew(File f, long from, boolean all) {
        try (RandomAccessFile r = new RandomAccessFile(f, "r")) {
            long len = r.length();
            if (all) { from = 0; runOnUiThread(() -> log.setText("")); }
            if (len <= from) return from;
            byte[] b = new byte[(int) (len - from)];
            r.seek(from); r.readFully(b);
            String s = new String(b, "UTF-8");
            runOnUiThread(() -> log.append(s));
            return len;
        } catch (IOException e) { return from; }
    }

    private static String readAll(File f) throws IOException {
        try (BufferedReader r = new BufferedReader(new FileReader(f))) { return r.readLine() == null ? "" : readFirst(f); }
    }
    private static String readFirst(File f) throws IOException {
        try (BufferedReader r = new BufferedReader(new FileReader(f))) { return r.readLine(); }
    }
    private static void deleteTree(File f) {
        File[] k = f.listFiles();
        if (k != null) for (File c : k) deleteTree(c);
        f.delete();
    }

    @Override protected void onDestroy() {
        super.onDestroy();
        Process.killProcess(Process.myPid());   // the runner keeps global state; every run starts a fresh process
    }
}
