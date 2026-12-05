package com.shadowxavier.hybrid;

import android.view.Surface;

/** Bridge to libhybridrunner.so: runs one Windows program through FEX + our Windows layer inside this process. */
final class NativeRunner {
    static { System.loadLibrary("hybridrunner"); }
    /** Returns the program's exit code. Output goes to logPath. surface may be null. */
    static native int run(String workDir, String exe, String logPath, String hookLibDir, Surface surface, String gameDir);
    private NativeRunner() {}
}
