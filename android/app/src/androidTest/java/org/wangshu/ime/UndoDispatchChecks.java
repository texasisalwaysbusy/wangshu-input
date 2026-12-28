package org.wangshu.ime;

import android.annotation.TargetApi;
import android.app.Instrumentation;
import android.content.Context;
import android.hardware.display.DisplayManager;
import android.os.Build;
import android.os.IBinder;
import android.os.SystemClock;
import android.view.Display;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.SurfaceControlViewHost;
import android.widget.TextView;

import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicReference;

/** Framework dispatch to an attached, private label. No IME selection, audio or global input. */
final class UndoDispatchChecks {
    static String run(Instrumentation instrumentation) throws Exception {
        if (Build.VERSION.SDK_INT < 30) {
            throw new ImeTestPolicy.SetupFailure("undo-dispatch needs Android 11 or newer");
        }
        return new Session(instrumentation).run();
    }

    @TargetApi(30)
    private static final class Session {
        private final Instrumentation instrumentation;
        private final CountDownLatch laidOut = new CountDownLatch(1);
        private final StringBuilder results = new StringBuilder();
        private final WangshuIme.UndoLabelBinding binding = new WangshuIme.UndoLabelBinding();
        private SurfaceControlViewHost host;
        private TextView label;
        private int clicks;
        private Object received;
        private int cases;

        Session(Instrumentation instrumentation) {
            this.instrumentation = instrumentation;
        }

        // Rethrow failures on the instrumentation thread, preserving the release path.
        private void main(Runnable step) {
            AtomicReference<Throwable> failure = new AtomicReference<>();
            instrumentation.runOnMainSync(() -> {
                try {
                    step.run();
                } catch (Throwable problem) {
                    failure.set(problem);
                }
            });
            Throwable t = failure.get();
            if (t instanceof Error) throw (Error) t;
            if (t instanceof RuntimeException) throw (RuntimeException) t;
            if (t != null) throw new IllegalStateException(t);
        }

        private void attach() {
            Context context = instrumentation.getTargetContext();
            DisplayManager manager = context.getSystemService(DisplayManager.class);
            Display display = manager == null ? null : manager.getDisplay(Display.DEFAULT_DISPLAY);
            if (display == null) throw new ImeTestPolicy.SetupFailure("no local display");
            Context displayContext = context.createDisplayContext(display);
            host = new SurfaceControlViewHost(displayContext, display, (IBinder) null);
            label = WangshuIme.createUndoLabel(displayContext, binding);
            label.setText("Undo");
            label.setFocusable(false);
            label.setSoundEffectsEnabled(false);
            label.setHapticFeedbackEnabled(false);
            label.addOnLayoutChangeListener((v, l, t, r, b, oldL, oldT, oldR, oldB) -> {
                if (v.isAttachedToWindow() && r > l && b > t) laidOut.countDown();
            });
            host.setView(label, 240, 96);
        }

        private void bind(Object token) {
            binding.bind(label, token);
            label.setOnClickListener(view -> {
                if (binding.accepts(view, token)) {
                    received = token;
                    clicks++;
                }
            });
        }

        private void touch(long down, int type) {
            MotionEvent event = MotionEvent.obtain(down, SystemClock.uptimeMillis(), type, 42f, 40f, 0);
            try {
                label.dispatchTouchEvent(event);
            } finally {
                event.recycle();
            }
        }

        private void key(long down, int action, int code, int repeats) {
            label.dispatchKeyEvent(new KeyEvent(down, SystemClock.uptimeMillis(), action, code, repeats));
        }

        private void sample(String name, int code, boolean change, boolean repeat, boolean posted,
                            boolean cancel) throws InterruptedException {
            Object original = new Object();
            Object active = change ? new Object() : original;
            CountDownLatch drained = new CountDownLatch(1);
            main(() -> {
                clicks = 0;
                received = null;
                bind(original);
                long down = SystemClock.uptimeMillis();
                if (code != 0) {
                    key(down, KeyEvent.ACTION_DOWN, code, 0);
                    if (!label.isPressed()) throw new ImeTestPolicy.SetupFailure(name + " key not armed");
                    bind(active);
                    if (repeat) key(down, KeyEvent.ACTION_DOWN, code, 1);
                    key(down, KeyEvent.ACTION_UP, code, 0);
                } else {
                    touch(down, MotionEvent.ACTION_DOWN);
                    if (!posted) bind(active);
                    touch(down, cancel ? MotionEvent.ACTION_CANCEL : MotionEvent.ACTION_UP);
                    if (posted) {
                        if (clicks != 0) throw new ImeTestPolicy.SetupFailure(name + " no queued click");
                        bind(active);
                    }
                }
                if (!label.post(drained::countDown)) {
                    throw new ImeTestPolicy.SetupFailure(name + " failed to post barrier");
                }
            });
            await(drained, name);
            main(() -> {
                boolean skip = change || cancel;
                if (clicks != (skip ? 0 : 1) || received != (skip ? null : original)) {
                    throw new AssertionError(name + " old gesture delivered to wrong action, clicks=" + clicks);
                }
                if (skip) label.performClick();
                if (clicks != 1 || received != active) {
                    throw new AssertionError(name + " fresh action unavailable");
                }
                results.append("PASS ").append(name).append('\n');
                cases++;
            });
        }

        private void await(CountDownLatch latch, String name) throws InterruptedException {
            if (!latch.await(5, TimeUnit.SECONDS)) {
                throw new ImeTestPolicy.SetupFailure(name + " frame or queue timeout");
            }
        }

        String run() throws Exception {
            try {
                main(this::attach);
                await(laidOut, "label");
                for (int code : new int[]{KeyEvent.KEYCODE_ENTER, KeyEvent.KEYCODE_NUMPAD_ENTER,
                        KeyEvent.KEYCODE_SPACE, KeyEvent.KEYCODE_DPAD_CENTER}) {
                    sample("same key " + code, code, false, false, false, false);
                    sample("changed key " + code, code, true, false, false, false);
                    sample("repeat key " + code, code, true, true, false, false);
                }
                sample("same press", 0, false, false, false, false);
                sample("changed press", 0, true, false, false, false);
                sample("same posted", 0, false, false, true, false);
                sample("changed posted", 0, true, false, true, false);
                sample("cancelled", 0, false, false, false, true);
                return results + "undo-dispatch " + cases + " label checks, no editor or audio";
            } finally {
                main(() -> {
                    if (host != null) host.release();
                });
            }
        }
    }
}
