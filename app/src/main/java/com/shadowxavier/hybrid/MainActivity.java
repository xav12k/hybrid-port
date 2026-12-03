package com.shadowxavier.hybrid;

import android.app.Activity;
import android.content.Intent;
import android.content.SharedPreferences;
import android.net.Uri;
import android.os.Bundle;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.TextView;

import java.io.File;
import java.io.FileOutputStream;
import java.io.OutputStream;

/** Launcher: pick game folder, start, export logs. The app holds no game files. */
public class MainActivity extends Activity {
    private static final int PICK_FOLDER = 1, PICK_LOG_DEST = 2;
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
        root.addView(status); root.addView(pick); root.addView(start); root.addView(logs);
        setContentView(root);
        pick.setOnClickListener(v -> startActivityForResult(new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE), PICK_FOLDER));
        start.setOnClickListener(v -> startGame());
        logs.setOnClickListener(v -> {
            Intent i = new Intent(Intent.ACTION_CREATE_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE)
                .setType("text/plain").putExtra(Intent.EXTRA_TITLE, "hybrid-log.txt");
            startActivityForResult(i, PICK_LOG_DEST);
        });
        refresh();
    }

    private void refresh() {
        String f = prefs.getString("folder", null);
        status.setText(f == null ? "No game folder picked yet." : "Game folder: " + f);
    }

    private void startGame() {
        // Next stage: check the folder, then launch the SDL native activity (FEX + DXVK).
        status.setText("Start is not wired yet (stage 4).");
    }

    @Override protected void onActivityResult(int req, int res, Intent data) {
        if (res != RESULT_OK || data == null) return;
        Uri u = data.getData();
        if (req == PICK_FOLDER) {
            getContentResolver().takePersistableUriPermission(u,
                Intent.FLAG_GRANT_READ_URI_PERMISSION);
            prefs.edit().putString("folder", u.toString()).apply();
            refresh();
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
