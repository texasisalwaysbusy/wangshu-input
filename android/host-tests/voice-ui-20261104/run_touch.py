"""Exercise the actual IME touch surface and gesture controllers against simulated views.
Run with the project path and a new output folder. No Android device, microphone, or store.
"""
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys

project, output = (Path(arg).resolve() for arg in sys.argv[1:3])
source = project / 'android/app/src/main/java/org/wangshu/ime'
fixture = Path(__file__).with_name('TouchOwnershipChecks.java')
java = Path(os.environ['JAVA_HOME']) / 'bin' / ('java.exe' if os.name == 'nt' else 'java')
output.mkdir(parents=True, exist_ok=False)
stubs = {
    'android/content/Context.java': 'package android.content; public class Context {}',
    'android/graphics/Rect.java': '''package android.graphics;
public class Rect { public int left, top, right, bottom; }
''',
    'android/view/ViewParent.java': '''package android.view;
public interface ViewParent { void requestDisallowInterceptTouchEvent(boolean value); }
''',
    'android/view/View.java': '''package android.view;
import android.graphics.Rect;
public class View {
    public static final int VISIBLE = 0;
    public int edge;
    public boolean pressed;
    public Runnable onRelease;
    public boolean isShown() { return true; }
    public void setPressed(boolean value) {
        pressed = value;
        if (!value && onRelease != null) {
            Runnable step = onRelease;
            onRelease = null;
            step.run();
        }
    }
    public boolean getLocalVisibleRect(Rect r) {
        r.left = r.top = 0;
        r.right = r.bottom = 100;
        return true;
    }
}
''',
    'android/view/MotionEvent.java': '''package android.view;
public class MotionEvent {
    public static final int ACTION_DOWN=0, ACTION_UP=1, ACTION_MOVE=2, ACTION_CANCEL=3,
            ACTION_POINTER_DOWN=5, ACTION_POINTER_UP=6;
    public final int action, id;
    public final long down, time;
    public final float x, y;
    public final float[] history;
    public MotionEvent(int action, int id, long down, long time, float x, float y, float... history) {
        this.action=action; this.id=id; this.down=down; this.time=time;
        this.x=x; this.y=y; this.history=history;
    }
    public int getPointerId(int index) { return id; }
    public int getActionMasked() { return action; }
    public int getActionIndex() { return 0; }
    public int findPointerIndex(int pointer) { return pointer==id ? 0 : -1; }
    public float getX(int i) { return x; }
    public float getY(int i) { return y; }
    public float getX() { return x; }
    public float getY() { return y; }
    public float getRawX() { return x; }
    public float getRawY() { return y; }
    public long getDownTime() { return down; }
    public long getEventTime() { return time; }
    public int getHistorySize() { return history.length; }
    public float getHistoricalX(int i, int h) { return x; }
    public float getHistoricalY(int i, int h) { return history[h]; }
    public long getHistoricalEventTime(int h) { return time-history.length+h; }
}
''',
    'android/widget/FrameLayout.java': '''package android.widget;
import android.content.Context;
import android.graphics.Rect;
import android.view.*;
public class FrameLayout extends View {
    public boolean intercepted;
    public FrameLayout(Context context) {}
    public ViewParent getParent() { return value -> intercepted=value; }
    public void offsetDescendantRectToMyCoords(View key, Rect r) {
        r.left += key.edge;
        r.right += key.edge;
    }
    public boolean dispatchTouchEvent(MotionEvent event) { return false; }
    protected void onWindowVisibilityChanged(int value) {}
    protected void onDetachedFromWindow() {}
    public void hide() { onWindowVisibilityChanged(4); }
    protected void onAttachedToWindow() {}
    public void attach() { onAttachedToWindow(); }
    public void show() { onWindowVisibilityChanged(VISIBLE); }
    public void detach() { onDetachedFromWindow(); }
}
''',
    'org/wangshu/ime/VoiceHoldOverlay.java': '''package org.wangshu.ime;
final class VoiceHoldOverlay {
    VoiceHoldController owner;
    boolean valid=true;
    boolean refreshReleaseRegions(VoiceHoldController.Token token, float x, float y) {
        return valid && owner.targets(token, new VoiceHoldController.Region(0,0,40,100),
                new VoiceHoldController.Region(160,0,200,100));
    }
}
''',
}
sources = [source / (name + '.java') for name in (
    'BackspaceGesture', 'VoiceHoldController', 'VoiceHoldTouchSurface')]
sources.append(fixture)
for name, text in stubs.items():
    f = output / name
    f.parent.mkdir(exist_ok=True, parents=True)
    f.write_text(text, encoding='utf-8')
    sources.append(f)
steps = []
for key, args in (
    ('compile', ['-m', 'jdk.compiler/com.sun.tools.javac.Main', '-encoding', 'UTF-8',
                 '-d', output, *sources]),
    ('run', ['-cp', output, 'org.wangshu.ime.TouchOwnershipChecks']),
):
    proc = subprocess.run([java, *args], cwd=output, capture_output=True, timeout=90)
    (output / (key + '.log')).write_bytes(proc.stdout + proc.stderr)
    print((proc.stdout + proc.stderr).decode('utf-8', errors='replace'), end='')
    steps.append({'name': key, 'exit': proc.returncode})
    if proc.returncode:
        break
inputs = [Path(__file__), *sources]
(output / 'RESULT.json').write_text(json.dumps({
    'steps': steps,
    'inputs': {str(f): hashlib.sha256(f.read_bytes()).hexdigest() for f in inputs},
    'scope': 'Simulated touch and timing with production controllers. Device NOT_RUN.',
}, indent=2), encoding='utf-8')
sys.exit(steps[-1]['exit'])
