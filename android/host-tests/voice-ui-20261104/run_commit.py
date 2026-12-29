"""Exercise actual voice commit methods against an isolated, reentrant editor."""
import ast
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys


root, output = (Path(value).resolve() for value in sys.argv[1:3])
java_root = root / "android/app/src/main/java/org/wangshu/ime"
source = Path(sys.argv[3]).resolve() if len(sys.argv) == 4 else java_root / "WangshuIme.java"
template = Path(__file__).with_name("VoiceCommitChecks.java.in")
extractor = Path(__file__).parents[1] / "mixed-integration-20261103/run_render_checks.py"
script = extractor.read_text(encoding="utf-8")
namespace = {}
exec(script[script.index("def take("):script.index("fragments=")], namespace)
text = source.read_text(encoding="utf-8")
signatures = [
    "private void observeVoiceSelection(",
    "private final class KeyTarget", "private Runnable boundKeyAction(",
    "private static final class EntryField",
    "static boolean sameVoiceSnapshot(", "static boolean voiceCommitVisible(",
    "private boolean voiceScope(", "private void showVoiceReview(", "private void attemptVoiceCommit(",
    "private void insertVoiceReview(", "private SplitSelection.Snapshot voiceSnapshot(",
    "private void clearVoiceUndo(", "private void undoVoiceInsertion(",
    "@Override public void onUpdateSelection(",
    "static SplitSelection.Snapshot connectionSnapshot(InputConnection editor){",
    "private static SplitSelection.Snapshot connectionSnapshot(",
]
signatures.extend(sig for sig in (
    "private boolean hostReportsComposing(", "private SplitSelection.Snapshot writableSnapshot(")
    if sig in text)
if "private boolean voiceWriteCurrent(" in text:
    signatures.append("private boolean voiceWriteCurrent(")
if "private boolean voiceResultCurrent(" in text:
    signatures.extend(["private boolean voiceResultCurrent(", "private void dispatchVoiceCommit("])
signatures.extend(["private static boolean voiceComposingSpan(", "private static CharSequence voiceNeighbor(",
                   "private boolean verifyVoiceTarget("])
bodies = [namespace["take"](text, signature) for signature in signatures]
if "private static final class ToolbarOpening" in text:
    bodies.append(namespace["take"](text, "private static final class ToolbarOpening"))
    bodies.append("private ToolbarOpening toolbarOpening;")
# Support older extracted methods. Current methods use the JVM grapheme adapter.
bodies = [body.replace("android.icu.text.BreakIterator", "java.text.BreakIterator") for body in bodies]
insert = "insertVoiceReview(generation);" if "insertVoiceReview(long " in text else "insertVoiceReview();"
output.mkdir()
test = output / "VoiceCommitChecks.java"
editor_actions = java_root / "EditorActions.java"
utf16 = namespace["take"](editor_actions.read_text(encoding="utf-8"), "static boolean validUtf16(")
test.write_text(template.read_text(encoding="utf-8").replace("/* METHODS */", "\n".join(bodies))
                .replace("/* PRESS */", insert).replace("/* UTF16 */", utf16), encoding="utf-8")
existing_stubs = extractor.parent.parent / "editor-boundary-20261103/run.py"
tree = ast.parse(existing_stubs.read_text(encoding="utf-8"))
table = ast.literal_eval(next(node.value for node in tree.body if isinstance(node, ast.Assign)
                              and any(isinstance(t, ast.Name) and t.id == "stubs" for t in node.targets)))
stubs = [java_root / "GraphemeMap.java", existing_stubs.parent / "GraphemeSource.java"]
for name in ("android/view/inputmethod/ExtractedText.java",
             "android/view/inputmethod/ExtractedTextRequest.java", "android/text/Spanned.java"):
    path = output / name
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(table[name], encoding="utf-8")
    stubs.append(path)
java = Path(os.environ["JAVA_HOME"]) / "bin/java.exe"
assert java.resolve().drive == output.drive == "E:"
commands = [
    [java, "-m", "jdk.compiler/com.sun.tools.javac.Main", "-encoding", "UTF-8", "-d", output,
     test, *stubs, java_root / "SplitSelection.java", java_root / "VoiceCommitUndo.java", java_root / "PreeditSelection.java"],
    [java, "-cp", output, "org.wangshu.ime.VoiceCommitChecks"],
]
steps = []
for label, command in zip(("compile", "run"), commands, strict=True):
    process = subprocess.run(command, cwd=output, capture_output=True, timeout=90)
    (output / (label + ".log")).write_bytes(process.stdout + process.stderr)
    print((process.stdout + process.stderr).decode("utf-8"), end="")
    steps.append({"name": label, "exit_code": process.returncode})
    if process.returncode:
        break
inputs = [source, template, Path(__file__), extractor, existing_stubs, editor_actions, *stubs,
          java_root / "SplitSelection.java",
          java_root / "VoiceCommitUndo.java", java_root / "PreeditSelection.java"]
(output / "RESULT.json").write_text(json.dumps({
    "steps": steps, "source_sha256": {str(path): hashlib.sha256(path.read_bytes()).hexdigest() for path in inputs},
    "scope": "Production voice commit methods, synthetic editors, idle typing watch and Java regex boundaries. No Android framework, device or microphone.",
}, indent=2), encoding="utf-8")
raise SystemExit(steps[-1]["exit_code"])
