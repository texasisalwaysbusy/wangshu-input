"""Host regression for the instrumentation entry point. No Android runtime, real APK or model."""
import hashlib
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys


# Keep this independent of dispatch in ImeInstrumentation. A renamed, lost, or
# redirected suite needs review, even when the corresponding Java still builds.
ROUTES = {
    "undo-dispatch": "UndoDispatch",
    "landscape-viewport": "LandscapeViewport",
    "toolbarui": "ToolbarUi",
    "learningui": "LearningUi",
    "mathui": "MathAssociationUi",
    "math-external": "ExternalMathUi",
    "emojiui": "EmojiUi",
    "learningstore": "LearningStore",
    "mathassociation": "MathAssociation",
    "backspaceui": "BackspaceUi",
    "backspacerebuild": "BackspaceUi:rebuild",
    "fuzzy": "FuzzyCandidate",
    "beforecaret": "BeforeCaretEditor",
    "voicehold": "VoiceHold",
    "personalcapacity": "PersonalCapacityRegression",
    "clipboard-fence-fake": "ClipboardFence",
    "clipboardui": "ClipboardUi",
    "clipboardstore": "ClipboardStore",
    "personalui": "PersonalUi",
    "personalstore": "PersonalStore",
    "settingsbackup": "SettingsBackup",
    "settingsui": "SettingsUi",
    "numeric": "NumericPanel",
    "editor": "EditorPanel",
    "case": "CaseMode",
    "candidates": "CandidatePanel",
    "hide": "Hide",
    "layout": "Layout",
    "switcher": "Switcher",
    "voice": "Voice",
    "voice-readonly": "Voice:readonly",
    "voice-english-readonly": "EnglishVoice",
}


def extract(source, has_helper):
    # Preserve onCreate, finishReplay, any intervening identity guards and all
    # dispatch through the first core action. Omit only editor helpers and the
    # rest of the large core body (including its try/catch and cleanup).
    markers = [
        "import android.provider.Settings;",
        "public final class ImeInstrumentation extends Instrumentation {",
        "    private String text(EditText editor)",
        "    private void awaitEditor(Activity activity,EditText editor)",
        '        check(NativeBridge.lookup("nihao",0)',
    ]
    if any(source.count(m) != 1 for m in markers):
        raise ValueError("Instrumentation extraction anchor missing or ambiguous")
    offsets = [source.index(m) for m in markers]
    imports, start, helpers, last, stop = offsets
    resume = source.index("\n", last) + 1
    if (offsets != sorted(offsets) or len(source[helpers:resume].splitlines()) != 3
            or not source[last:resume].strip().endswith(";}")):
        raise ValueError("Check editor helper boundaries")
    prefix = source[:imports] + source[start:helpers] + source[resume:stop]
    for marker in ("void onCreate(Bundle args)", "void onStart()", "void finishReplay()",
                   "Bundle result=new Bundle();try{", "check(DataFiles.initialize("):
        if prefix.count(marker) != 1:
            raise ValueError("Missing or repeated fragment: " + marker)
    for marker in ("InstalledApkIdentity.check(", "void finishBlocked("):
        if prefix.count(marker) != int(has_helper):
            raise ValueError("Incomplete identity check: " + marker)
    if set(re.findall(r'suite\.equals\("([^"]+)"\)', prefix)) != set(ROUTES) | {"core"}:
        raise ValueError("Review test suite allowlist")
    return prefix + "        } finally {}\n    }\n}\n"


STUBS = {
    "Bundle": """package android.os;
public final class Bundle extends java.util.HashMap<String,Object> {
    public Bundle() {}
    public Bundle(Bundle other) { super(other); }
    public void putString(String key, String value) { put(key, value); }
    public void putInt(String key, int value) { put(key, value); }
    public String getString(String key) { return getString(key, null); }
    public String getString(String key, String fallback) {
        Object v = get(key);
        return v instanceof String ? (String)v : fallback;
    }
}
""",
    "ApplicationInfo": """package android.content.pm;
public class ApplicationInfo {
    public String packageName, sourceDir;
    public String[] splitSourceDirs;
}
""",
    "AssetManager": "package android.content.res; public class AssetManager {}\n",
    "Context": """package android.content;
import android.content.pm.ApplicationInfo;
import android.content.res.AssetManager;
public class Context {
    public String name, moved;
    public ApplicationInfo info = new ApplicationInfo();
    public int reads;
    public boolean deny, lateSplit;
    private final java.util.List<String> trace;
    public Context(String pkg, String file, java.util.List<String> events) {
        name = info.packageName = pkg;
        info.sourceDir = file;
        trace = events;
    }
    public String getPackageName() { return name; }
    public ApplicationInfo getApplicationInfo() {
        if (deny) throw new SecurityException("synthetic-denial-detail");
        if (++reads > 1) {
            if (moved != null) info.sourceDir = moved;
            if (lateSplit) info.splitSourceDirs = new String[]{"late-split"};
        }
        return info;
    }
    public AssetManager getAssets() { trace.add("assets"); return new AssetManager(); }
}
""",
    "Activity": """package android.app;
public class Activity { public static final int RESULT_OK = -1, RESULT_CANCELED = 0; }
""",
    "Log": """package android.util;
public class Log { public static int i(String tag, String text) { return 0; } }
""",
    "Instrumentation": """package android.app;
import android.os.Bundle;
import android.content.Context;
public class Instrumentation {
    public final java.util.List<String> trace = new java.util.ArrayList<>();
    public Context target, test;
    public Bundle proof, result;
    public int starts;
    public Context getContext() { return test; }
    public Context getTargetContext() { return target; }
    public void onCreate(Bundle args) {}
    public void onStart() {}
    public void start() { starts++; onStart(); }
    public void sendStatus(int code, Bundle data) {
        trace.add("proof:" + code);
        proof = new Bundle(data);
    }
    public void finish(int code, Bundle data) {
        trace.add("finish:" + code);
        result = new Bundle(data);
    }
}
""",
    "VoiceProfileReplay": """package org.wangshu.ime;
import android.os.Bundle;
public final class VoiceProfileReplay {
    public static Bundle run(android.content.res.AssetManager assets, String profile,
                             String flow, String input) {
        IdentityChecks.hit("replay:" + profile + ":" + flow + ":" + input);
        Bundle result = new Bundle();
        result.putString("status", "PASS");
        return result;
    }
}
""",
}


def action_stubs():
    # Restrict the signatures so dispatch drift cannot silently lose a flag.
    for name in sorted({v.split(":")[0] for v in ROUTES.values()}):
        yield "class " + name + "Checks {"
        extra = ", ImeTestDiagnostics d" if name == "CandidatePanel" else ""
        yield f'    static String run(ImeInstrumentation i{extra}) {{ return IdentityChecks.hit("{name}"); }}'
        if name == "Voice":
            yield ('    static String run(ImeInstrumentation i, boolean live) {'
                   ' return IdentityChecks.hit(live ? "Voice:live" : "Voice:readonly"); }')
        if name == "BackspaceUi":
            yield ('    static String runRebuild(ImeInstrumentation i) {'
                   ' return IdentityChecks.hit("BackspaceUi:rebuild"); }')
        yield "}"


CHECKS = """package org.wangshu.ime;
import android.content.Context;
import android.os.Bundle;
import java.nio.file.Path;
import java.util.Collections;
import java.util.Map;
import java.util.function.Consumer;

final class BuildConfig {
    static final String PROFILE = System.getProperty("profile");
    static final boolean BASIC_TYPING_PREVIEW = PROFILE.equals("Preview");
    static final boolean DEV_XASR = PROFILE.equals("X");
    static final String APPLICATION_ID = "org.wangshu.ime" +
        (DEV_XASR ? ".xasrlab" : BASIC_TYPING_PREVIEW ? ".typingpreview" : "");
}
final class DataFiles {
    static int initialize(Context c) {
        IdentityChecks.hit("DataFiles.initialize");
        return 100001;
    }
}
final class ImeTestDiagnostics {
    ImeTestDiagnostics(ImeInstrumentation i, String suite, boolean synthetic) {
        IdentityChecks.hit("diagnostics:" + suite + ":" + synthetic);
    }
    String summary() { return ""; }
    void record(String s) {}
    void close() {}
}

public final class IdentityChecks {
    static final String APP = BuildConfig.APPLICATION_ID, TEST = APP + ".test";
    static final String MAIN = "mainApkSha256", RUNNER = "testApkSha256";
    static final String XID = "apk-identity", REPLAY = "voice-profile-replay";
    static final boolean X = BuildConfig.DEV_XASR, PREVIEW = BuildConfig.BASIC_TYPING_PREVIEW;
    static final String TAG = BuildConfig.PROFILE;
    static String mainHash, testHash, wrongMain, wrongTest, emptyHash;
    static Path dir;
    static ImeInstrumentation active;
    static int total, failed, coreCalls, unexpectedCore;
    static String hit(String event) { active.trace.add(event); return "stub"; }
    static String file(String name) { return dir.resolve(name).toString(); }

    private final ImeInstrumentation i = new ImeInstrumentation();
    private Bundle args = new Bundle();
    private IdentityChecks(String suite) {
        i.target = new Context(APP, file("main.apk"), i.trace);
        i.test = new Context(TEST, file("test.apk"), i.trace);
        if (suite != null) args.putString("suite", suite);
        args.putString(MAIN, mainHash);
        args.putString(RUNNER, testHash);
        args.putString("diagnostics", "synthetic-only");
    }

    private void replay(String profile) {
        args.putString("replayProfile", profile);
        args.putString("replayFlow", "stream");
        args.putString("replayInput", "synthetic-pulse");
    }

    private boolean matches(String expected) {
        if (i.starts != 1) return false;
        String trace = String.join(",", i.trace);
        Map<String,String> id = Map.of("identity", "MATCH", "mainPackage", APP,
                                      "testPackage", TEST, MAIN, mainHash, RUNNER, testHash);
        if (i.proof != null && !i.proof.equals(id)) return false;
        if (i.result != null && (i.result.toString().contains(dir.toString())
                || i.result.toString().contains("synthetic-denial-detail"))) return false;
        if ("identity".equals(expected)) {
            Bundle complete = new Bundle();
            complete.putAll(id);
            complete.putString("status", "PASS");
            complete.putString("functional", "NOT_RUN");
            return trace.equals("finish:-1") && complete.equals(i.result);
        }
        if ("reject".equals(expected) || "blocked".equals(expected)) {
            // Invalid identity must not emit a proof. An unrecognized suite
            // can be denied either before or after publishing a valid pair.
            if (!(trace.equals("finish:0") ||
                  (expected.equals("blocked") && trace.equals("proof:1,finish:0")))) return false;
            return i.result != null && "BLOCKED".equals(i.result.getString("status"))
                && (!expected.equals("reject") ||
                    ("NOT_RUN".equals(i.result.getString("functional"))
                     && !"MATCH".equals(i.result.getString("identity"))));
        }
        String actions = "proof:1,";
        if (expected.equals("core")) {
            return trace.equals(actions + "diagnostics:core:true,DataFiles.initialize");
        }
        if (expected.equals("CandidatePanel")) actions += "diagnostics:candidates:true,";
        return trace.equals(actions + expected + ",finish:-1");
    }

    static void probe(String name, String suite, String expected, Consumer<IdentityChecks> prepare) {
        IdentityChecks c = new IdentityChecks(suite);
        prepare.accept(c);
        active = c.i;
        total++;
        String error = "";
        boolean ok = false;
        try {
            active.onCreate(c.args);
            ok = c.matches(expected);
        } catch (RuntimeException | AssertionError e) {
            error = " exception=" + e.getClass().getSimpleName();
        }
        int calls = Collections.frequency(active.trace, "DataFiles.initialize");
        coreCalls += calls;
        if (!expected.equals("core")) unexpectedCore += calls;
        if (!ok) failed++;
        System.out.println("APK_ID " + TAG + " " + name + (ok ? " PASS" : " FAIL")
            + " DataFiles.initialize=" + calls + " trace=" + String.join(",", active.trace) + error);
    }

    private static void route(String suite, String action) {
        boolean allowed = !X && (!PREVIEW || suite.equals("core") || suite.equals("candidates")
                || suite.equals("undo-dispatch") || suite.equals("landscape-viewport"));
        probe("valid-" + suite, suite, allowed ? action : "blocked", c -> {});
        probe("stale-main-" + suite, suite, "reject", c -> c.args.putString(MAIN, wrongMain));
        probe("stale-test-" + suite, suite, "reject", c -> c.args.putString(RUNNER, wrongTest));
    }

    private static void invalidInputs() {
        probe("unknown", "typo-core", "blocked", c -> {});
        probe("unknown-no-identity", "typo-core", "reject", c -> {
            c.args.remove(MAIN);
            c.args.remove(RUNNER);
        });
        probe("null-bundle", null, "reject", c -> c.args = null);
        probe("absent-suite", null, "reject", c -> {});
        probe("empty-suite", "", "reject", c -> {});
        probe("wrong-type-suite", null, "reject", c -> c.args.putInt("suite", 1));
        probe("spaced-suite", "core ", "blocked", c -> {});
        probe("no-digests", "core", "reject", c -> { c.args.remove(MAIN); c.args.remove(RUNNER); });
        probe("swapped", XID, "reject", c -> {
            c.args.putString(MAIN, testHash);
            c.args.putString(RUNNER, mainHash);
        });
        probe("identical-hashes-and-bytes", XID, "reject", c -> {
            c.i.test.info.sourceDir = file("main-copy.apk");
            c.args.putString(RUNNER, mainHash);
        });
        probe("same-file", XID, "reject", c -> c.i.test.info.sourceDir = file("main.apk"));
        for (String key : new String[]{MAIN, RUNNER}) {
            String digest = key.equals(MAIN) ? mainHash : testHash;
            probe(key + "-absent", XID, "reject", c -> c.args.remove(key));
            probe(key + "-type", XID, "reject", c -> c.args.putInt(key, 1));
            probe(key + "-null", XID, "reject", c -> c.args.putString(key, null));
            probe(key + "-short", XID, "reject", c -> c.args.putString(key, digest.substring(1)));
            probe(key + "-space", XID, "reject", c -> c.args.putString(key, " " + digest));
            probe(key + "-upper", XID, "reject", c -> c.args.putString(key, digest.toUpperCase(java.util.Locale.ROOT)));
            probe(key + "-nonhex", XID, "reject", c -> c.args.putString(key, "g" + digest.substring(1)));
        }
    }

    private Context side(boolean main) { return main ? i.target : i.test; }

    private static void metadata(boolean main) {
        String p = main ? "main" : "test";
        String other = main ? "org.wangshu.other" : "org.wangshu.other.test";
        probe(p + "-null-context", XID, "reject", c -> {
            if (main) c.i.target = null; else c.i.test = null;
        });
        probe(p + "-null-info", XID, "reject", c -> c.side(main).info = null);
        probe(p + "-context-package", XID, "reject", c -> c.side(main).name = other);
        probe(p + "-metadata-package", XID, "reject", c -> c.side(main).info.packageName = other);
        probe(p + "-split", XID, "reject", c -> c.side(main).info.splitSourceDirs = new String[]{"split.apk"});
        probe(p + "-late-split", XID, "reject", c -> c.side(main).lateSplit = true);
        probe(p + "-late-move", XID, "reject", c -> c.side(main).moved = file(p + "-copy.apk"));
        probe(p + "-denied", XID, "reject", c -> c.side(main).deny = true);
        probe(p + "-missing", XID, "reject", c -> c.side(main).info.sourceDir = file("missing.apk"));
        probe(p + "-null-path", XID, "reject", c -> c.side(main).info.sourceDir = null);
        probe(p + "-directory", XID, "reject", c -> c.side(main).info.sourceDir = dir.toString());
        probe(p + "-relative", XID, "reject", c -> c.side(main).info.sourceDir = p + ".apk");
        probe(p + "-empty", XID, "reject", c -> {
            c.side(main).info.sourceDir = file("empty.apk");
            c.args.putString(main ? MAIN : RUNNER, emptyHash);
        });
        probe(p + "-same-length-change", XID, "reject", c -> c.side(main).info.sourceDir = file(p + "-bad.apk"));
    }

    private static void replayCases() {
        String profile = X ? "xasr-dev" : "production";
        probe("replay", REPLAY, PREVIEW ? "blocked" : "assets,replay:" + profile + ":stream:synthetic-pulse",
              c -> c.replay(profile));
        probe("replay-missing", REPLAY, "reject", c -> { c.replay(profile); c.args.remove(MAIN); });
        probe("replay-stale-main", REPLAY, "reject", c -> { c.replay(profile); c.args.putString(MAIN, wrongMain); });
        probe("replay-stale-test", REPLAY, "reject", c -> { c.replay(profile); c.args.putString(RUNNER, wrongTest); });
        probe("replay-typo", "voice-profile-repla", "blocked", c -> c.replay(profile));
        if (X) {
            probe("X-production", REPLAY, "blocked", c -> c.replay("production"));
            probe("X-missing-profile", REPLAY, "blocked", c -> {});
            probe("X-test-package", REPLAY, "reject", c -> {
                c.replay(profile);
                c.i.test.name = c.i.test.info.packageName = "org.wangshu.ime.test";
            });
        }
        for (String key : new String[]{"replayInput", "replayFlow", "replayProfile"}) {
            probe("identity-with-" + key, XID, "blocked", c -> c.args.putString(key, ""));
            probe("core-with-" + key, "core", "blocked", c -> c.args.putString(key, ""));
        }
    }

    public static void main(String[] argv) {
        dir = Path.of(argv[0]);
        mainHash = argv[1];
        testHash = argv[2];
        wrongMain = argv[3];
        wrongTest = argv[4];
        emptyHash = argv[5];
        probe("identity", XID, "identity", c -> c.args.remove("diagnostics"));
        probe("identity-stale-main", XID, "reject", c -> c.args.putString(MAIN, wrongMain));
        probe("identity-stale-test", XID, "reject", c -> c.args.putString(RUNNER, wrongTest));
        probe("identity-empty-splits", XID, "identity", c -> {
            c.i.target.info.splitSourceDirs = c.i.test.info.splitSourceDirs = new String[0];
        });
        invalidInputs();
        metadata(true);
        metadata(false);
        replayCases();
        route("core", "core");
@ROUTES@
        System.out.println("APK_ID_SUMMARY " + TAG + " total=" + total + " failed=" + failed
                + " DataFiles.initialize=" + coreCalls + " unexpectedCore=" + unexpectedCore);
        if (failed != 0 || unexpectedCore != 0 || coreCalls != (X ? 0 : 1)) System.exit(1);
    }
}
"""


def tool(name):
    path = shutil.which(name)
    if not path:
        raise FileNotFoundError(name)
    return Path(path).resolve(strict=True)


def main(repo, output):
    java, javac = tool("java"), tool("javac")
    source = repo / "android/app/src/androidTest/java/org/wangshu/ime"
    runner = source / "ImeInstrumentation.java"
    identity = source / "InstalledApkIdentity.java"
    entry = runner.read_bytes()
    helper = identity.read_bytes() if identity.is_file() else None
    fragment = extract(entry.decode("utf-8").replace("\r\n", "\n"), helper is not None)
    generated = dict(STUBS)
    generated["ImeInstrumentation"] = fragment
    if helper is not None:
        generated["InstalledApkIdentity"] = helper.decode("utf-8")
    routes = "\n".join(f'        route("{suite}", "{event}");' for suite, event in ROUTES.items())
    generated["IdentityChecks"] = CHECKS.replace("@ROUTES@", routes) + "\n".join(action_stubs()) + "\n"

    output.mkdir()
    classes = output / "classes"
    classes.mkdir()
    sources = []
    for name, text in generated.items():
        path = output / (name + ".java")
        path.write_bytes(text.encode("utf-8"))
        sources.append(path)
    for path, data in ((runner, entry), (identity, helper), (output / runner.name, fragment.encode("utf-8"))):
        sha = hashlib.sha256(data).hexdigest() if data is not None else "absent"
        print("SOURCE" if path.parent == source else "FRAGMENT", path.name, sha, flush=True)

    # Exercise a one-byte tail after the helper's 64 KiB read. Changing just
    # this tail must invalidate the pair even with the exact same test file.
    hashes = {}
    for name, data in (("main", bytes(range(256)) * 256 + b"m"), ("test", b"test-fixture")):
        for suffix, blob in (("", data), ("-copy", data), ("-bad", data[:-1] + b"!")):
            (output / (name + suffix + ".apk")).write_bytes(blob)
            hashes[name + suffix] = hashlib.sha256(blob).hexdigest()
    (output / "empty.apk").write_bytes(b"")
    expected = [hashes[k] for k in ("main", "test", "main-bad", "test-bad")]
    expected.append(hashlib.sha256(b"").hexdigest())

    env = dict(os.environ, TEMP=str(output), TMP=str(output), TMPDIR=str(output))
    options = ["-XX:-UsePerfData", "-Djava.io.tmpdir=" + str(output), "-Duser.home=" + str(output)]
    subprocess.run([javac, *("-J" + option for option in options), "-encoding", "UTF-8",
                    "-proc:none", "-classpath", classes, "-d", classes, *sources],
                   cwd=output, env=env, timeout=60, check=True)
    codes = []
    for profile in ("Full", "Preview", "X"):
        attempt = subprocess.run([java, *options, "-Dprofile=" + profile, "-cp", classes,
                                  "org.wangshu.ime.IdentityChecks", output, *expected],
                                 cwd=output, env=env, timeout=45)
        codes.append(attempt.returncode)
    print("JVM Full Preview X", *codes)
    return int(any(codes))


if __name__ == "__main__":
    raise SystemExit(main(*(Path(s).resolve() for s in sys.argv[1:])))
