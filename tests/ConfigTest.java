import com.shadowxavier.hybrid.*;
import java.util.*;

public class ConfigTest {
    static void check(boolean c, String m) { if (!c) { System.out.println("FAIL: " + m); System.exit(1); } }
    public static void main(String[] a) {
        HybridConfig c = new HybridConfig();
        check(c.toJson().contains("\"cpu_backend\": \"fex_jit\""), "default backend");
        c.renderScale = 500; c.fpsCap = 77; c.framesQueued = 9; c.cpuBackend = "nonsense";
        c.gpuDriver = "custom"; c.customDriverPath = "";
        String j = c.toJson();
        check(j.contains("\"render_scale\": 100") && j.contains("\"fps_cap\": 60") && j.contains("\"frames_queued\": 3"), "clamp");
        check(j.contains("\"cpu_backend\": \"fex_jit\"") && j.contains("\"gpu_driver\": \"system\""), "clamp strings");
        c.applyPreset("Battery"); check(c.fpsCap == 30, "battery preset");
        c.applyPreset("Performance"); check(c.framesQueued == 1, "performance preset");

        Set<String> good = new HashSet<>(Arrays.asList("WWE2K19_x64.exe", "steam_api64.dll", "Bink2w64.dll", "oo2core_6_win64.dll", "D3DCompiler_47.dll", "pac"));
        check(new FolderCheck(good).ok(), "good folder");
        Set<String> bad = new HashSet<>(good); bad.add("steam_api64.cdx"); bad.add("codex64.dll");
        FolderCheck f = new FolderCheck(bad);
        check(!f.ok() && f.unsupported.size() == 2, "unsupported detected");
        Set<String> miss = new HashSet<>(good); miss.remove("bink2w64.dll"); miss.remove("Bink2w64.dll");
        check(new FolderCheck(miss).missing.contains("bink2w64.dll"), "missing detected");
        System.out.println("PASS");
    }
}
