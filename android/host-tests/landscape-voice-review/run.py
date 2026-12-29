"""Measure real viewport and review wiring with synthetic vertical view geometry."""
from pathlib import Path
import hashlib
import json
import re
import subprocess
import sys

project = Path(sys.argv[1]).resolve(strict=True)
output = Path(sys.argv[2]).resolve()
output.mkdir(parents=True, exist_ok=False)
here = Path(__file__).resolve().parent
app = project / 'android/app/src/main/java/org/wangshu/ime'
ime = app / 'WangshuIme.java'
viewport = app / 'LandscapeKeyboardViewport.java'
legacy = project / 'tests/jvm/LandscapeViewportPolicyChecks.java'
fixture = here / 'VoiceReviewLayoutChecks.java.in'
views = here / 'LayoutViews.java.in'
sources = [ime, viewport, legacy, fixture, views, Path(__file__).resolve()]


def digests():
    return {p.name: hashlib.sha256(p.read_bytes()).hexdigest() for p in sources}


def fragment(value, first, end):
    if value.count(first) != 1:
        raise ValueError(first)
    start = value.index(first)
    return value[start:value.index(end, start)]


def method(value, name):
    if value.count(name) != 1:
        raise ValueError(name)
    start = value.index(name)
    depth = 0
    for pos in range(value.index('{', start), len(value)):
        depth += int(value[pos] == '{') - int(value[pos] == '}')
        if not depth:
            return value[start:pos+1]
    raise ValueError(name)


def write(path, value):
    with path.open('x', encoding='utf-8', newline='\n') as dest:
        dest.write(value)


def run(name, command):
    result = subprocess.run(command, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=90)
    with (output / (name + '.log')).open('xb') as dest:
        dest.write(result.stdout)
    print(result.stdout.decode('utf-8', errors='replace'), end='')
    return result.returncode


before = digests()
raw = ime.read_text(encoding='utf-8')
code = fixture.read_text(encoding='utf-8')
mount = method(raw, 'public View onCreateInputView()')
rebuild = method(raw, 'private void rebuild()')
review = fragment(rebuild, 'voiceReviewPanel=null;', 'keys=column();')
layout = fragment(mount, 'root.setPadding(', 'voiceOverlay=null;')
for marker in ('landscapeViewport.setKeyboard(root)', 'inputSurface.addView(landscapeViewport'):
    if marker not in layout:
        raise ValueError(marker)
for marker in ('root.addView(voiceReviewPanel)', 'voiceReviewPanel.addView(review)',
               'voiceResultCurrent(', 'voiceScroll.addView(transcript)'):
    if marker not in review:
        raise ValueError(marker)
for marker in ('toolbar.setVisibility(buffer.length()==0?View.VISIBLE:View.GONE)',
               'candidateLine.setVisibility(buffer.length()>0?View.VISIBLE:View.GONE)',
               'composition.setSingleLine(true)', 'dp(48)', 'root.addView(buildToolbar())'):
    if marker not in raw:
        raise ValueError(marker)
for token, actual in [
        ('__DP__', method(raw, 'private int dp(int n)')),
        ('__COMPACT__', method(raw, 'private boolean compact()')),
        ('__KEY__', method(raw, 'private int keyHeight()')),
        ('__CREATE__', layout.replace('android.widget.FrameLayout.LayoutParams', 'FrameLayout.LayoutParams')),
        ('__REVIEW__', review),
        ('__ADD__', method(raw, 'private void add(LinearLayout r,String label,float weight,Runnable action)'))]:
    if code.count(token) != 1:
        raise ValueError(token)
    code = code.replace(token, actual)

view = viewport.read_text(encoding='utf-8')
write(output / viewport.name, re.sub(r'^import android\..*;$', '', view, flags=re.MULTILINE))
write(output / 'LayoutViews.java', views.read_text(encoding='utf-8'))
write(output / 'VoiceReviewLayoutChecks.java', code)
generated = sorted(output.glob('*.java'))
classes = output / 'classes'
classes.mkdir()
rc = run('compile', ['java', '-XX:-UsePerfData', '-m', 'jdk.compiler/com.sun.tools.javac.Main',
                    '-proc:none', '-encoding', 'UTF-8', '-source', '17', '-target', '17',
                    '-d', str(classes), *map(str, generated), str(legacy)])
runs = {'compile': rc}
if not rc:
    for name in ('LandscapeViewportPolicyChecks', 'VoiceReviewLayoutChecks'):
        runs[name] = run(name, ['java', '-XX:-UsePerfData', '-Xmx192m', '-cp', str(classes),
                                'org.wangshu.ime.' + name])
if before != digests():
    raise ValueError('layout source changed while running')
record = dict(scope='synthetic layout on JVM', Android='NOT_RUN', interaction='NOT_RUN',
              inputs=before, generated={p.name: hashlib.sha256(p.read_bytes()).hexdigest() for p in generated},
              exit=runs, success=not any(runs.values()))
write(output / 'RESULT.json', json.dumps(record, indent=2))
sys.exit(int(not record['success']))
