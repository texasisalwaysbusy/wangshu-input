"""Replay actual toolbar speech and review methods. All audio, editors and clipboard are synthetic."""
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys

isolation = sys.argv[-1:] == ["--require-x-isolation"]
device = sys.argv[-1:] == ["--require-device-preview"]
argv = sys.argv[1:-1] if isolation or device else sys.argv[1:]
if len(argv) not in (2, 3):
    raise SystemExit("run_toolbar.py PROJECT OUTPUT [WangshuIme.java] [--require-x-isolation | --require-device-preview]")
project, output = (Path(arg).resolve() for arg in argv[:2])
root = project / "android/app/src/main/java/org/wangshu/ime"
source = Path(argv[2]).resolve() if len(argv) == 3 else root / "WangshuIme.java"
extractor = Path(__file__).parents[1] / "mixed-integration-20261103/run_render_checks.py"
entry = extractor.read_text(encoding="utf-8")
scope = {}
exec(entry[entry.index("def take("):entry.index("fragments=")], scope)
take = scope["take"]
original = source.read_text(encoding="utf-8")
methods = [
    "private static final class EntryField",
    "private boolean voiceScope(", "private boolean voiceWriteCurrent(",
    "private boolean voiceResultCurrent(", "private void showVoiceReview(",
    "private void startVoice(", "private void cancelVoice()", "private void copyVoiceReview(",
]
methods += [sig for sig in (
    "private static final class ToolbarOpening",
    "private static final class ToolbarVoice", "private boolean toolbarVoiceCurrent(",
    "private boolean acceptToolbarVoice(", "private boolean releaseDeviceRecognizer(",
    "private void failToolbarVoice(", "private void completeToolbarVoice(",
    "private void startBundledVoice(", "private void startDeviceVoice(",
    "private void warnCaptureCleanup(",
) if sig in original]
template = Path(__file__).with_name("ToolbarVoiceChecks.java.in")
text = template.read_text(encoding="utf-8")
if "private static final class ToolbarVoice" not in original:
    if isolation or device:
        raise SystemExit("Selected check requires split local and device entries")
    # Historic toolbar sources predate the separate device start method.
    text = text[:text.index("    // X-isolation begin")] + text[text.index("    // X-isolation end"):]
# Evaluate the production visibility condition without the Android TextView.
if "private void refreshCompositionStatus()" in original:
    status = take(original, "private void refreshCompositionStatus()")
    end = status.index("?voiceState:")
    setter = "composition.setText("
    flag = status[status.rindex(setter, 0, end)+len(setter):end]
    if flag not in ("offlineTask!=null", "(offlineTask!=null||recognizer!=null)"):
        raise ValueError("Unexpected voice status guard")
else:
    if device:
        raise ValueError("Device preview requires a status guard")
    flag = "offlineTask!=null"
text = text.replace("/* DISPLAY */", flag)
actions = root / "EditorActions.java"
channel = root / "VoiceEditChannel.java"
text = text.replace("/* UTF16 */", take(actions.read_text(encoding="utf-8"), "static boolean validUtf16("))
text = text.replace("/* LINK */", take(channel.read_text(encoding="utf-8"), "static boolean fieldAvailable("))
copy = "if(revision==voiceReviewRevision)copyVoiceReview();"
if "private void copyVoiceReview(long " in original:
    copy = "copyVoiceReview(revision);"
text = text.replace("/* COPY */", copy).replace("/* METHODS */", "\n".join(take(original, sig) for sig in methods))
if "private ToolbarVoice toolbarVoice;" in original:
    text = text.replace("/* FIELDS */", "private ToolbarVoice toolbarVoice;")
if "private static final class ToolbarOpening" in original:
    text = text.replace("private ToolbarVoice toolbarVoice;", "private ToolbarVoice toolbarVoice; private ToolbarOpening toolbarOpening;")
output.mkdir()
temporary = output / "tmp"
temporary.mkdir()
java = Path(os.environ["JAVA_HOME"]) / "bin/java.exe"
assert java.resolve().drive == output.resolve().drive == source.resolve().drive == "E:"
env = dict(os.environ, TEMP=str(temporary), TMP=str(temporary), JAVA_TOOL_OPTIONS=
           f'-Duser.home="{temporary}" -Djava.io.tmpdir="{temporary}" -Dfile.encoding=UTF-8 -XX:-UsePerfData')
fixture = output / "ToolbarVoiceChecks.java"
fixture.write_text(text, encoding="utf-8")
commands = {
    "compile": [java, "-m", "jdk.compiler/com.sun.tools.javac.Main", "-proc:none", "-encoding", "UTF-8",
                "-d", output, fixture],
    "run": [java, "-cp", output, "org.wangshu.ime.ToolbarVoiceChecks" + ("$XIsolation" if isolation else "$DevicePreview" if device else "")],
}
steps = {}
for label, args in commands.items():
    command = list(map(str, args))
    result = subprocess.run(command, env=env, cwd=output, capture_output=True, timeout=90)
    logs = result.stdout + result.stderr
    (output / (label + ".log")).write_bytes(logs)
    print(logs.decode("utf-8", errors="replace"), end="")
    steps[label] = {"command":command,"exit":result.returncode, "log_sha256":hashlib.sha256(logs).hexdigest()}
    if result.returncode:
        break
inputs = {str(path): hashlib.sha256(path.read_bytes()).hexdigest()
          for path in (source, template, Path(__file__), extractor, actions, channel)}
with (output/"RESULT.json").open("x", encoding="utf-8") as receipt:
    json.dump({"scope":"Actual selected methods with synthetic recognition, clipboard and editors",
               "inputs_sha256":inputs,"steps":steps}, receipt, indent=2)
    receipt.write("\n")
raise SystemExit(result.returncode)
