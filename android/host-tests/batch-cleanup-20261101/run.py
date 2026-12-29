#!/usr/bin/env python3
"""Compile actual split adapter methods against a synthetic, connection-scoped host.
No Android SDK, device, IPC, installation, network, or real user text is used.
Usage: run.py PROJECT OUTPUT [IME_SOURCE_OVERRIDE]
"""
from pathlib import Path
import hashlib, json, subprocess, sys

project = Path(sys.argv[1]).resolve()
out = Path(sys.argv[2]).resolve()
src = project / 'android/app/src/main/java/org/wangshu/ime'
ime = Path(sys.argv[3]).resolve() if len(sys.argv) > 3 else src / 'WangshuIme.java'
text = ime.read_text()

def extract(prefix, text=text):
    assert text.count(prefix) == 1, (prefix, text.count(prefix))
    start = text.index(prefix)
    brace = text.index('{', start)
    depth, end = 1, brace + 1
    while depth:
        depth += (text[end] == '{') - (text[end] == '}')
        end += 1
    return text[start:end]

methods = '\n'.join(extract(p) for p in [
    'public boolean insert(Object candidate,',
    'private static final class SplitOwner ', 'public Object splitOwner()',
    'public boolean splitCurrent(', 'private boolean splitFieldCurrent(', 'public SplitSelection.Snapshot snapshotSplit(',
    'private boolean ownedTokenSelected(', 'public boolean replaceSplit(', 'private SplitSelection.Snapshot snapshotFrom(',
    'private static SplitSelection.Snapshot connectionSnapshot(',
    'static SplitSelection.Snapshot connectionSnapshot(InputConnection editor){'] +
    [name for name in ('private SplitSelection.Snapshot writableSnapshot(', 'private boolean hostReportsComposing(', 'private static boolean voiceComposingSpan(')
     if name in text]).replace('android.icu.text.BreakIterator', 'java.text.BreakIterator')
editor_actions = src / 'EditorActions.java'
editor_text = editor_actions.read_text(encoding='utf-8')
valid_utf16 = extract('static boolean validUtf16(', editor_text)
for signature in ('static boolean hasComposition(', 'boolean unchangedForDeletion(', 'long readMark(', 'boolean unchangedSinceRead(',
                  'BooleanSupplier trackReplacement(',
                  'static boolean matchesReplacement('):
    valid_utf16 += '\n' + extract(signature, editor_text)
if 'static boolean checkReplacement(' in editor_text:
    valid_utf16 += '\n' + extract('static boolean checkReplacement(', editor_text)
template = Path(__file__).with_name('BatchCleanupChecks.java.in').read_text()
assert template.count('/* ACTUAL_OWNER_METHODS */') == 1
out.mkdir(parents=True, exist_ok=True)
# Share the existing editor-boundary platform stubs.
import ast
platform = Path(__file__).parent.parent / 'editor-boundary-20261103' / 'run.py'
tree = ast.parse(platform.read_text(encoding='utf-8'))
stubs = ast.literal_eval(next(n.value for n in tree.body if isinstance(n, ast.Assign)
                         and any(isinstance(t, ast.Name) and t.id == 'stubs' for t in n.targets)))
graphemes = [src / 'GraphemeMap.java', platform.parent / 'GraphemeSource.java']
boundaries = [str(item) for item in graphemes]
for key in ('android/os/Build.java', 'android/view/inputmethod/SurroundingText.java'):
    stub = out / Path(key).name
    stub.write_text(stubs[key], encoding='utf-8')
    boundaries.append(str(stub))
java = out / 'BatchCleanupChecks.java'
java.write_text(template.replace('/* ACTUAL_OWNER_METHODS */', methods)
                .replace('/* ACTUAL_UTF16_CHECK */', valid_utf16), encoding='utf-8')
span = out / 'Spanned.java'
span.write_text('''package android.text;
public interface Spanned extends CharSequence {
    int SPAN_COMPOSING = 256;
    Object[] getSpans(int from, int to, Class<?> type);
    int getSpanFlags(Object value);
}
''', encoding='utf-8')
classes = out / 'classes'
classes.mkdir(exist_ok=True)
sources = [platform, *graphemes, src / 'SplitSelection.java', ime, editor_actions, Path(__file__), Path(__file__).with_name('BatchCleanupChecks.java.in')]
receipt = {'scope': 'Extracted production adapter with Java regex boundaries and actual SplitSelection, synthetic host only; Android NOT_RUN',
           'sha256': {str(p): hashlib.sha256(p.read_bytes()).hexdigest() for p in sources}}
(out / 'source-receipt.json').write_text(json.dumps(receipt, indent=2) + '\n')
compile_cmd = ['java', '-XX:-UsePerfData', 'com.sun.tools.javac.Main', '-proc:none', '-d', str(classes), str(src / 'SplitSelection.java'), str(java), str(span), *boundaries]
compiled = subprocess.run(compile_cmd)
if compiled.returncode:
    sys.exit(compiled.returncode)
sys.exit(subprocess.run(['java', '-XX:-UsePerfData', '-cp', str(classes), 'org.wangshu.ime.BatchCleanupChecks']).returncode)
