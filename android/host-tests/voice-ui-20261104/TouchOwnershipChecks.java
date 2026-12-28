package org.wangshu.ime;

import android.content.Context;
import android.view.MotionEvent;
import android.view.View;
import java.util.ArrayDeque;
import static android.view.MotionEvent.*;
import static org.wangshu.ime.VoiceHoldController.*;

/** The surface, timer state machines, and their callbacks run on one owner thread. */
public final class TouchOwnershipChecks implements BackspaceGesture.Host, Host {
    private static int checks, failures;
    private static final int ERASE = 40, SPACE = 140;
    private final ArrayDeque<Runnable> timers = new ArrayDeque<>();
    private final VoiceHoldController voice = new VoiceHoldController(this, (ms, step) -> {
        timers.addLast(step);
        return () -> timers.remove(step);
    }, 300, 8);
    private final BackspaceGesture erase = new BackspaceGesture(this, (ms, step) -> {
        timers.addLast(step);
        return () -> timers.remove(step);
    }, 300, 30, 60);
    private int taps, deleted, bulk, starts, finishes, cancels, commits;
    private boolean recording, newline;
    private Target released;
    private Runnable afterDelete, afterSpace, afterCancel, afterPreview, afterCommit;
    private final class Panel {
        final VoiceHoldTouchSurface surface = new VoiceHoldTouchSurface(new Context());
        final View key = new View(), space = new View();
        final VoiceHoldOverlay overlay = new VoiceHoldOverlay();
        Panel() {
            space.edge = 100;
            overlay.owner = voice;
            surface.controller(voice);
            surface.backspaceController(erase);
            surface.spaceKey(space);
            surface.backspaceKey(key);
            surface.voiceLayer(overlay);
        }
        void event(int action, long down, long time, int x, int y, float... history) {
            surface.dispatchTouchEvent(new MotionEvent(action, 3, down, time, x, y, history));
        }
        void down(long time, int x) { event(ACTION_DOWN, time, time, x, 60); }
        void up(long time, int x) { event(ACTION_UP, time, time + 50, x, 60); }
        void cancel(long time, int x) { event(ACTION_CANCEL, time, time + 60, x, 60); }
    }
    private final Panel panel = new Panel();
    private TouchOwnershipChecks() {
        voice.bindInputSession(8);
        erase.bind(8);
    }
    public BackspaceGesture.DeleteResult deleteOne(long session) {
        deleted++;
        Runnable step = afterDelete;
        afterDelete = null;
        if (step != null) step.run();
        return new BackspaceGesture.DeleteResult(true, false);
    }
    public boolean deleteBeforeCaret(long session) { bulk++; return true; }
    public void preview(boolean armed) {
        if (armed && afterPreview != null) {
            Runnable step = afterPreview;
            afterPreview = null;
            step.run();
        }
    }
    public boolean beginVoice(Token token) { starts++; recording = true; return true; }
    public void finishVoice(Token token) { finishes++; recording = false; }
    public void cancelVoice(Token token, CancelReason reason) {
        cancels++;
        recording = false;
        Runnable step = afterCancel;
        afterCancel = null;
        if (step != null) step.run();
    }
    public void tapSpace(long session) {
        taps++;
        Runnable step = afterSpace;
        afterSpace = null;
        if (step != null) step.run();
    }
    public void commitPreview(Token token, String text, Completion action) {
        commits++;
        newline = action.appendNewline();
        released = action.releasedAt;
        Runnable step = afterCommit;
        afterCommit = null;
        if (step != null) step.run();
    }
    public void discardPreview(Token token, CancelReason reason) {}
    public void update(State state) {}
    public void failed(Token token, String message) { throw new AssertionError(message); }
    private void tick() { if (!timers.isEmpty()) timers.removeFirst().run(); }
    private void check(String label, boolean ok) {
        checks++;
        if (!ok) failures++;
        System.out.printf("%s %s tap=%d erase=%d bulk=%d start=%d end=%d cancel=%d commit=%d recording=%b timers=%d eraseState=%s voiceState=%s%n",
                ok ? "PASS" : "FAIL", label, taps, deleted, bulk, starts, finishes, cancels, commits,
                recording, timers.size(), erase.phase(), voice.state().phase);
    }
    private void settled(String label, boolean ok) {
        tick(); tick(); tick();
        check(label, ok && timers.isEmpty() && erase.phase() == BackspaceGesture.Phase.IDLE
                && !recording && !voice.busy() && !panel.key.pressed && !panel.space.pressed);
    }
    private void unboundDelete() {
        erase.unbind();
        boolean down = panel.surface.dispatchTouchEvent(new MotionEvent(ACTION_DOWN,3,100,100,ERASE,60));
        boolean up = panel.surface.dispatchTouchEvent(new MotionEvent(ACTION_UP,3,100,130,ERASE,60));
        settled("rejected delete cannot fall through to child click", down && up && deleted==0);
        erase.bind(9);
        panel.down(200, ERASE);
        panel.up(200, ERASE);
        settled("ordinary delete after a rejected contact", deleted==1);
    }

    private void nested(String cause, int next, boolean cancel) {
        Runnable newer = () -> panel.down(900, next);
        switch (cause) {
            case "delete":
                afterDelete = newer;
                panel.down(100, ERASE);
                panel.up(100, ERASE);
                break;
            case "space":
                afterSpace = newer;
                panel.down(100, SPACE);
                panel.up(100, SPACE);
                break;
            case "cancel":
                afterCancel = newer;
                panel.down(100, SPACE);
                tick();
                panel.event(ACTION_CANCEL, 100, 500, SPACE, 60);
                break;
            case "result":
                afterCommit = newer;
                panel.down(100, SPACE);
                tick();
                voice.result(voice.state().token, "示例");
                panel.event(ACTION_UP, 100, 500, SPACE, 60);
                break;
            case "history":
                afterPreview = newer;
                panel.down(100, ERASE);
                tick();
                panel.event(ACTION_MOVE, 100, 501, ERASE, 10, 12, 8);
                break;
            case "pressed":
                panel.key.onRelease = newer;
                panel.down(100, ERASE);
                panel.up(100, ERASE);
                break;
            default: throw new AssertionError();
        }
        String label = cause + "-" + next + (cancel ? "-cancel" : "-up");
        panel.up(100, ERASE);
        panel.cancel(100, SPACE);
        boolean captured = next == ERASE
                ? panel.key.pressed && erase.phase() == BackspaceGesture.Phase.ARMED
                : panel.space.pressed && voice.state().phase == Phase.ARMED;
        check(label + "-capture", captured && timers.size() == 1);
        if (cancel) panel.cancel(900, next);
        else panel.up(900, next);
        int firstDeletes = cause.equals("delete") || cause.equals("history") || cause.equals("pressed") ? 1 : 0;
        int firstTaps = cause.equals("space") ? 1 : 0;
        int held = cause.equals("cancel") || cause.equals("result") ? 1 : 0;
        settled(label + "-end", deleted == firstDeletes + (!cancel && next == ERASE ? 1 : 0)
                && taps == firstTaps + (!cancel && next == SPACE ? 1 : 0)
                && starts == held && finishes + cancels == held && bulk == 0
                && commits == (cause.equals("result") ? 1 : 0));
    }
    private void previousPanel(int x, int event, boolean active) {
        Panel old = new Panel();
        if (active) {
            old.down(100, x);
            erase.cancel();
            voice.cancel(CancelReason.WINDOW_CHANGED);
        }
        panel.down(500, x);
        if (event == 0) old.surface.hide();
        if (event == 1) old.surface.detach();
        if (event == 2) {
            old.surface.backspaceController(null);
            old.surface.controller(null);
        }
        old.up(100, x);
        panel.up(500, x);
        settled("previous-panel-" + x + "-" + event + "-" + active,
                x == ERASE ? deleted == 1 && taps == 0 : deleted == 0 && taps == 1);
    }
    private void voiceRelease(int location, RightAction action, boolean early) {
        voice.rightAction(action, "操作", "");
        panel.down(100, SPACE);
        tick();
        Token original = voice.state().token;
        if (early) voice.result(original, "示例");
        panel.event(ACTION_UP, 100, 500, location, 60);
        voice.result(original, "示例");
        voice.result(original, "重复");
        boolean discard = location == 20;
        settled("release-" + location + "-" + action + "-" + early,
                starts == 1 && finishes == (discard ? 0 : 1) && cancels == (discard ? 1 : 0)
                && commits == (discard ? 0 : 1) && taps == 0
                && (discard || released == (location == 180 ? Target.RIGHT_ACTION : Target.CENTER))
                && newline == (location == 180 && action == RightAction.NEWLINE));
    }
    private void stop(int x, String cause) {
        panel.down(100, x);
        tick();
        Token original = voice.state().token;
        switch (cause) {
            case "hidden": panel.surface.hide(); break;
            case "detach": panel.surface.detach(); break;
            case "cancel": panel.event(ACTION_CANCEL, 100, 500, x, 60); break;
            case "multi": panel.event(ACTION_POINTER_DOWN, 100, 500, x, 60); break;
            case "replace": panel.down(500, x); panel.cancel(500, x); break;
            default: throw new AssertionError();
        }
        panel.event(ACTION_UP, 100, 600, x, 60);
        if (original != null) voice.result(original, "过期");
        settled("stop-" + x + "-" + cause, starts == (x == SPACE ? 1 : 0) && cancels == starts
                && finishes == 0 && commits == 0 && taps == 0 && deleted == (x == ERASE ? 1 : 0));
    }
    private void waiting() {
        panel.down(100, SPACE);
        tick();
        Token original = voice.state().token;
        panel.event(ACTION_UP, 100, 450, SPACE, 60);
        panel.surface.hide();
        voice.result(original, "过期");
        settled("hidden-while-waiting", starts == 1 && finishes == 1 && cancels == 1 && commits == 0);
    }
    private void regular(int x) {
        panel.down(500, x);
        panel.down(500, x);
        panel.down(100, x);
        panel.cancel(100, x);
        panel.up(100, x);
        panel.up(500, x);
        panel.up(500, x);
        settled("tap-duplicate-" + x, (x == ERASE ? deleted == 1 && taps == 0 : deleted == 0 && taps == 1));
    }
    private void batch(boolean armed) {
        panel.down(100, ERASE);
        tick(); tick();
        if (armed) panel.event(ACTION_MOVE, 100, 710, ERASE, 8);
        panel.event(ACTION_UP, 100, 800, ERASE, armed ? 8 : 60);
        settled("repeat-and-bulk-" + armed, deleted == 2 && bulk == (armed ? 1 : 0));
    }
    private void closed(int x, boolean detach, boolean nested) {
        panel.down(100, SPACE);
        tick();
        if (nested) afterCancel = () -> panel.down(700, x);
        if (detach) panel.surface.detach();
        else panel.surface.hide();
        if (!nested) panel.down(700, x);
        tick(); tick();
        boolean stopped = !recording && starts == 1 && cancels == 1 && deleted == 0
                && taps == 0 && timers.isEmpty() && !voice.busy()
                && erase.phase() == BackspaceGesture.Phase.IDLE;
        if (detach) panel.surface.attach();
        else panel.surface.show();
        panel.down(1000, x);
        panel.up(1000, x);
        settled("window-" + x + "-" + detach + "-" + nested, stopped
                && (x == ERASE ? deleted == 1 && taps == 0 : deleted == 0 && taps == 1));
    }
    private void replacement(int first, int last) {
        panel.down(100, first);
        panel.down(200, last);
        panel.cancel(100, first);
        panel.up(100, first);
        panel.up(200, last);
        settled("switch-" + first + "-" + last, last == SPACE
                ? taps == 1 && deleted == 0 : taps == 0 && deleted == 1);
    }
    private void lost(int x, int action) {
        panel.down(100, x);
        panel.surface.dispatchTouchEvent(new MotionEvent(action, 7, 100, 150, x, 60));
        panel.up(100, x);
        settled("lost-pointer-" + x + "-" + action, starts == 0 && deleted == 0 && taps == 0);
    }
    private void invalidTargets() {
        panel.down(100, SPACE);
        tick();
        Token token = voice.state().token;
        panel.overlay.valid = false;
        panel.event(ACTION_UP, 100, 550, 180, 60);
        voice.result(token, "过期");
        settled("invalid-voice-targets", starts == 1 && cancels == 1 && finishes == 0 && commits == 0);
    }
    private void replay(int x, boolean cancelled, boolean older) {
        panel.down(500, x);
        if (cancelled) panel.cancel(500, x);
        else panel.up(500, x);
        long first = older ? 300 : 500;
        panel.down(first, x);
        panel.up(first, x);
        panel.down(900, x);
        panel.up(900, x);
        int expected = cancelled ? 1 : 2;
        settled("replay-" + x + "-" + cancelled + "-" + older,
                x == ERASE ? deleted == expected && taps == 0 : taps == expected && deleted == 0);
    }
    private void retired(int x) {
        Panel old = new Panel();
        old.down(100, x);
        old.surface.retire();
        old.surface.show();
        old.down(200, x);
        old.up(200, x);
        panel.down(500, x);
        old.surface.detach();
        panel.up(500, x);
        settled("retired-" + x, x == ERASE ? deleted == 1 && taps == 0 : deleted == 0 && taps == 1);
    }
    public static void main(String[] ignored) {
        new TouchOwnershipChecks().invalidTargets();
        for (int x : new int[]{ERASE, SPACE}) {
            for (int action : new int[]{ACTION_UP, ACTION_MOVE}) new TouchOwnershipChecks().lost(x, action);
            for (int end : new int[]{ERASE, SPACE}) new TouchOwnershipChecks().replacement(x, end);
            for (boolean hide : new boolean[]{false,true})
                for (boolean nested : new boolean[]{false,true}) new TouchOwnershipChecks().closed(x, hide, nested);
            for (boolean cancelled : new boolean[]{false,true})
                for (boolean older : new boolean[]{false,true})
                    new TouchOwnershipChecks().replay(x, cancelled, older);
            new TouchOwnershipChecks().regular(x);
            new TouchOwnershipChecks().retired(x);
            for (String cause : new String[]{"hidden","detach","cancel","multi","replace"})
                new TouchOwnershipChecks().stop(x, cause);
            for (boolean active : new boolean[]{false,true}) {
                for (String cause : new String[]{"delete","space","cancel","result","history","pressed"})
                    new TouchOwnershipChecks().nested(cause, x, active);
                for (int event = 0; event < 3; event++)
                    new TouchOwnershipChecks().previousPanel(x, event, active);
            }
        }
        new TouchOwnershipChecks().unboundDelete();
        new TouchOwnershipChecks().waiting();
        for (boolean early : new boolean[]{false,true}) {
            new TouchOwnershipChecks().batch(early);
            for (int x : new int[]{20,100,180})
                for (RightAction action : new RightAction[]{RightAction.KEEP_TEXT, RightAction.NEWLINE})
                    new TouchOwnershipChecks().voiceRelease(x, action, early);
        }
        System.out.printf("TOTAL %d failures %d%n", checks, failures);
        if (failures != 0) System.exit(1);
    }
}
