package com.shadowxavier.hybrid;

import android.app.Activity;
import android.content.Intent;
import android.content.SharedPreferences;
import android.database.Cursor;
import android.net.Uri;
import android.provider.DocumentsContract;
import android.os.Bundle;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.TextView;

import java.io.File;
import java.util.HashSet;
import java.util.Set;
import java.io.FileOutputStream;
import java.io.OutputStream;

/** Launcher: pick game folder, start, export logs. The app holds no game files. */
public class MainActivity extends Activity {
    private static final int PICK_FOLDER = 1, PICK_LOG_DEST = 2, PICK_DRIVER = 3;
    private TextView status;
    private SharedPreferences prefs;

    @Override protected void onCreate(Bundle b) {
        super.onCreate(b);
        prefs = getSharedPreferences("hybrid", MODE_PRIVATE);
        LinearLayout root = new LinearLayout(this);
        root.setOrientation(LinearLayout.VERTICAL);
        root.setPadding(48, 48, 48, 48);
        status = new TextView(this);
        Button pick = new Button(this); pick.setText("Pick game folder");
        Button start = new Button(this); start.setText("Start");
        Button logs = new Button(this); logs.setText("Export logs");
        Button settings = new Button(this); settings.setText("Settings");
        Button t1 = new Button(this); t1.setText("Test: exceptions");
        Button t3 = new Button(this); t3.setText("Test: show colours on screen");
        t3.setOnClickListener(v -> startActivity(new Intent(this, RunActivity.class).putExtra("exe", "hello_d3d11_present.exe").putExtra("hidelog", true)));
        Button t4 = new Button(this); t4.setText("Test: draw a triangle (shaders)");
        t4.setOnClickListener(v -> startActivity(new Intent(this, RunActivity.class).putExtra("exe", "hello_d3d11_draw.exe").putExtra("hidelog", true)));
        Button t2 = new Button(this); t2.setText("Test: Direct3D 11 clear (GPU)");
        t1.setOnClickListener(v -> startActivity(new Intent(this, RunActivity.class).putExtra("exe", "hello_seh.exe")));
        t2.setOnClickListener(v -> startActivity(new Intent(this, RunActivity.class).putExtra("exe", "hello_d3d11_clear.exe")));
        Button lastLog = new Button(this); lastLog.setText("Show / share last test log");
        lastLog.setOnClickListener(v -> {
            String t = lastRunLog();
            status.setText(t);
            Intent i = new Intent(Intent.ACTION_SEND).setType("text/plain").putExtra(Intent.EXTRA_TEXT, t);
            startActivity(Intent.createChooser(i, "Share log"));
        });
        android.widget.EditText gp = new android.widget.EditText(this); gp.setHint("Game folder path");
        gp.setText(prefs.getString("gamepath", "/storage/emulated/0/WWE2K23"));
        android.widget.EditText ge = new android.widget.EditText(this); ge.setHint("Game exe name");
        ge.setText(prefs.getString("gameexe", "WWE2K23.exe"));
        Button allFiles = new Button(this); allFiles.setText("1) Allow access to all files");
        allFiles.setOnClickListener(v -> startActivity(new Intent(android.provider.Settings.ACTION_MANAGE_ALL_FILES_ACCESS_PERMISSION,
            Uri.parse("package:" + getPackageName()))));
        Button runGame = new Button(this); runGame.setText("2) Run the game exe (log only)");
        runGame.setOnClickListener(v -> {
            prefs.edit().putString("gamepath", gp.getText().toString().trim()).putString("gameexe", ge.getText().toString().trim()).apply();
            startActivity(new Intent(this, RunActivity.class).putExtra("exe", ge.getText().toString().trim())
                .putExtra("gamedir", gp.getText().toString().trim()));
        });
        Button drvBtn = new Button(this);
        final String[] drvs = {"auto", "a7xx", "a8xx", "stock", "custom"};
        drvBtn.setText("GPU driver: " + prefs.getString("driver", "auto") + " (tap to change)");
        drvBtn.setOnClickListener(v -> {
            String cur = prefs.getString("driver", "auto"); int i = 0;
            for (int k = 0; k < drvs.length; k++) if (drvs[k].equals(cur)) i = k;
            String nx = drvs[(i + 1) % drvs.length];
            prefs.edit().putString("driver", nx).apply();
            drvBtn.setText("GPU driver: " + nx + " (tap to change)");
        });
        Button imp = new Button(this); imp.setText("Import my own GPU driver (.zip)");
        imp.setOnClickListener(v -> startActivityForResult(new Intent(Intent.ACTION_OPEN_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE).setType("*/*"), PICK_DRIVER));
        root.addView(drvBtn); root.addView(imp);
        root.addView(allFiles); root.addView(gp); root.addView(ge); root.addView(runGame);
        root.addView(t1); root.addView(t2); root.addView(t3); root.addView(t4); root.addView(lastLog);
        root.addView(status); root.addView(pick); root.addView(start); root.addView(settings); root.addView(logs);
        settings.setOnClickListener(v -> startActivity(new Intent(this, SettingsActivity.class)));
        android.widget.ScrollView sv = new android.widget.ScrollView(this); sv.addView(root); setContentView(sv);
        pick.setOnClickListener(v -> startActivityForResult(new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE), PICK_FOLDER));
        start.setOnClickListener(v -> startGame());
        logs.setOnClickListener(v -> {
            Intent i = new Intent(Intent.ACTION_CREATE_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE)
                .setType("text/plain").putExtra(Intent.EXTRA_TITLE, "hybrid-log.txt");
            startActivityForResult(i, PICK_LOG_DEST);
        });
        refresh();
    }

    /** Unpacks a GPU driver zip (adrenotools format: meta.json + the .so) into the app's own folder and selects it. */
    private String importDriver(Uri u) {
        try {
            File dir = new File(getFilesDir(), "drivers/custom");
            File[] old = dir.listFiles(); if (old != null) for (File f : old) f.delete();
            dir.mkdirs();
            String so = null; boolean meta = false;
            try (java.util.zip.ZipInputStream z = new java.util.zip.ZipInputStream(getContentResolver().openInputStream(u))) {
                java.util.zip.ZipEntry e; byte[] buf = new byte[65536];
                while ((e = z.getNextEntry()) != null) {
                    if (e.isDirectory()) continue;
                    String n = new File(e.getName()).getName();          // flat: only the file name counts
                    if (!(n.equals("meta.json") || n.endsWith(".so"))) continue;
                    try (OutputStream o = new FileOutputStream(new File(dir, n))) { int k; while ((k = z.read(buf)) > 0) o.write(buf, 0, k); }
                    if (n.equals("meta.json")) meta = true; else so = n;
                }
            }
            if (so == null) return "That zip has no driver (.so) inside.";
            if (!meta) try (java.io.FileWriter w = new java.io.FileWriter(new File(dir, "meta.json"))) {
                w.write("{\"schemaVersion\":1,\"name\":\"custom\",\"libraryName\":\"" + so + "\"}"); }
            prefs.edit().putString("driver", "custom").apply();
            return "Driver imported (" + so + ") and selected. Run a GPU test now.";
        } catch (Exception e) { return "Could not import the driver: " + e; }
    }

    /** Tail of the last test run's log; a run that crashed leaves only what it printed before. */
    private String lastRunLog() {
        try {
            File d = new File(getFilesDir(), "hybrid-test");
            StringBuilder sb = new StringBuilder();
            File c = new File(d, "crash.txt");
            if (c.exists()) sb.append("--- crash.txt ---\n").append(tail(c, 3000)).append("\n");
            File r = new File(d, "run.log");
            if (r.exists()) {
                // short view: drop the long extension list and the NULL proc-address noise
                StringBuilder keep = new StringBuilder();
                for (String ln : tail(r, 60000).split("\n")) {
                    if (ln.contains("device extensions:") || ln.contains("-> NULL") || ln.startsWith("[watch") || ln.startsWith("== fpcall")) continue;
                    keep.append(ln.length() > 300 ? ln.substring(0, 300) + "..." : ln).append("\n");
                }
                String[] all = tail(r, 60000).split("\n");
                java.util.List<String> watch = new java.util.ArrayList<>();
                for (String ln : all) if (ln.startsWith("[watch")) watch.add(ln);
                keep.append("watchdog lines: ").append(watch.size()).append("\n");
                for (int i = Math.max(0, watch.size() - 2); i < watch.size(); i++) {
                    String w = watch.get(i).replaceAll("[0-9]+:(binder|Signal|perfetto|ADB|Jit|HeapTask|Reference|Finalizer|ActivityHelper|Miui|[0-9]+-Scout|Profile|Timer|FramePredict|SurfaceSync|hwui|com\\.sh)[^ ]*", "").replaceAll(" +", " ");
                    keep.append(w.length() > 1200 ? w.substring(0, 1200) : w).append("\n");
                }
                String k = keep.toString();
                sb.append("--- run.log (short) ---\n").append(k.length() > 5000 ? k.substring(k.length() - 5000) : k).append("\n");
            }
            File[] logs = d.listFiles((dir, n) -> n.endsWith(".log") && !n.equals("run.log"));
            if (logs != null) for (File f : logs) {
                String all = tail(f, 400000);
                int rec = all.split("recreating swapchain", -1).length - 1;
                StringBuilder w = new StringBuilder();
                for (String ln : all.split("\n")) if (ln.startsWith("warn:") || ln.startsWith("err:")) w.append(ln).append("\n");
                String wt = w.toString();
                sb.append("--- ").append(f.getName()).append(": swapchain rebuilt ").append(rec).append(" times ---\n")
                  .append(wt.length() > 2000 ? wt.substring(wt.length() - 2000) : wt).append("\n");
            }
            return sb.length() == 0 ? "No test log yet." : sb.toString();
        } catch (Exception e) { return "Could not read the log: " + e; }
    }

    private static String tail(File f, int max) throws java.io.IOException {
        byte[] b = new byte[(int) Math.min(f.length(), max)];
        try (java.io.RandomAccessFile r = new java.io.RandomAccessFile(f, "r")) { r.seek(f.length() - b.length); r.readFully(b); }
        return new String(b, "UTF-8");
    }

    @Override protected void onResume() { super.onResume(); if (prefs != null && new File(getFilesDir(), "hybrid-test/run.log").exists()) status.setText(lastRunLog()); }

    private void refresh() {
        String f = prefs.getString("folder", null);
        if (f == null) { status.setText("No game folder picked yet."); return; }
        FolderCheck fc = checkFolder(Uri.parse(f));
        status.setText("Game folder picked.\n" + (fc == null ? "Could not read the folder." : fc.summary()));
    }

    private void startGame() {
        String f = prefs.getString("folder", null);
        FolderCheck fc = f == null ? null : checkFolder(Uri.parse(f));
        if (fc == null || !fc.ok()) { status.setText(fc == null ? "Pick the game folder first." : fc.summary()); return; }
        try {
            HybridConfig cfg = new ConfigStore(this).load();
            new ConfigStore(this).writeJson(cfg);
            // Next stage: launch the SDL native activity (FEX + DXVK) and read hybrid_config.json.
            status.setText("Settings saved. Starting the game is not wired yet (stage 4).");
        } catch (Exception e) { status.setText("Could not save settings: " + e.getMessage()); }
    }

    /** Lists the file names in the picked folder (top level only) and checks them. */
    private FolderCheck checkFolder(Uri tree) {
        try {
            Uri children = DocumentsContract.buildChildDocumentsUriUsingTree(tree, DocumentsContract.getTreeDocumentId(tree));
            Set<String> names = new HashSet<>();
            try (Cursor c = getContentResolver().query(children,
                    new String[]{DocumentsContract.Document.COLUMN_DISPLAY_NAME}, null, null, null)) {
                if (c == null) return null;
                while (c.moveToNext()) names.add(c.getString(0));
            }
            return new FolderCheck(names);
        } catch (Exception e) { return null; }
    }

    @Override protected void onActivityResult(int req, int res, Intent data) {
        if (res != RESULT_OK || data == null) return;
        Uri u = data.getData();
        if (req == PICK_FOLDER) {
            getContentResolver().takePersistableUriPermission(u,
                Intent.FLAG_GRANT_READ_URI_PERMISSION);
            prefs.edit().putString("folder", u.toString()).apply();
            refresh();
        } else if (req == PICK_DRIVER) {
            status.setText(importDriver(u));
        } else if (req == PICK_LOG_DEST) {
            try (OutputStream o = getContentResolver().openOutputStream(u)) {
                File log = new File(getFilesDir(), "hybrid.log");
                if (log.exists()) {
                    java.nio.file.Files.copy(log.toPath(), o);
                } else {
                    o.write("No log yet.\n".getBytes());
                }
            } catch (Exception e) { status.setText("Log export failed: " + e.getMessage()); }
        }
    }
}
