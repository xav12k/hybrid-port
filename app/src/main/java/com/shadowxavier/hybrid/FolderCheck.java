package com.shadowxavier.hybrid;

import java.util.ArrayList;
import java.util.List;
import java.util.Locale;
import java.util.Set;

/** Checks the names of the files in the picked game folder. Pure Java, no Android classes. */
public class FolderCheck {
    public static final String[] REQUIRED = {
        "WWE2K19_x64.exe", "steam_api64.dll", "bink2w64.dll", "oo2core_6_win64.dll", "d3dcompiler_47.dll"
    };
    // Leftovers from modified copies. These are not supported.
    public static final String[] UNSUPPORTED = {"codex64.dll", "steam_emu.ini", "steamclient64.dll"};

    public final List<String> missing = new ArrayList<>();
    public final List<String> unsupported = new ArrayList<>();

    public FolderCheck(Set<String> fileNames) {
        Set<String> lower = new java.util.HashSet<>();
        for (String n : fileNames) lower.add(n.toLowerCase(Locale.ROOT));
        for (String r : REQUIRED) if (!lower.contains(r.toLowerCase(Locale.ROOT))) missing.add(r);
        for (String u : UNSUPPORTED) if (lower.contains(u)) unsupported.add(u);
        for (String n : lower) if (n.endsWith(".cdx")) unsupported.add(n);
    }

    public boolean ok() { return missing.isEmpty() && unsupported.isEmpty(); }

    public String summary() {
        if (ok()) return "Game folder looks good.";
        StringBuilder sb = new StringBuilder();
        if (!missing.isEmpty()) sb.append("Missing: ").append(String.join(", ", missing)).append("\n");
        if (!unsupported.isEmpty())
            sb.append("Unsupported files found: ").append(String.join(", ", unsupported))
              .append("\nUse a clean Steam install (Verify integrity of game files).");
        return sb.toString().trim();
    }
}
