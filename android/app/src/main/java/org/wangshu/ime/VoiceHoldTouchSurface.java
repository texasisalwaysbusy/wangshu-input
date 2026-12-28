package org.wangshu.ime;

import android.content.Context;
import android.graphics.Rect;
import android.view.*;
import android.widget.FrameLayout;

/** Keep this outer surface attached while the inner keys are replaced by the voice layer. */
public final class VoiceHoldTouchSurface extends FrameLayout {
    private VoiceHoldController controller;
    private BackspaceGesture eraser;
    private View spaceKey, eraseKey;
    private VoiceHoldOverlay voiceLayer;
    private Contact active;
    // A released recording can still be waiting for its final result.
    private VoiceHoldController.Token owned;
    private long dispatchGeneration;
    private long lastKeyDown = Long.MIN_VALUE;
    private boolean retired, detached, hidden;

    private static final class Contact {
        final long downTime;
        final int pointer;
        final BackspaceGesture erase;
        final VoiceHoldController voice;
        long eraseToken = -1;
        VoiceHoldController.Token voiceToken;
        View pressed;

        Contact(MotionEvent event, BackspaceGesture erase, VoiceHoldController voice) {
            downTime = event.getDownTime();
            pointer = event.getPointerId(0);
            this.erase = erase;
            this.voice = voice;
        }

        void releaseKey() {
            View key = pressed;
            pressed = null;
            if (key != null) key.setPressed(false);
        }

        void cancel(VoiceHoldController.CancelReason reason) {
            if (erase != null) erase.cancel(eraseToken);
            else voice.cancel(voiceToken, reason);
        }
    }

    public VoiceHoldTouchSurface(Context context) { super(context); }

    public void controller(VoiceHoldController value) {
        if (controller == value) return;
        VoiceHoldController old = controller;
        VoiceHoldController.Token token = owned;
        Contact contact = active;
        controller = value;
        owned = null;
        if (old != null) old.cancel(token, VoiceHoldController.CancelReason.WINDOW_CHANGED);
        if (contact != null && contact.voice != null) end(contact);
    }

    public void backspaceController(BackspaceGesture value) {
        if (eraser == value) return;
        Contact contact = active;
        eraser = value;
        if (contact != null && contact.erase != null) cancel(contact);
    }

    public void spaceKey(View value) { spaceKey = value; }
    public void backspaceKey(View value) { eraseKey = value; }
    void voiceLayer(VoiceHoldOverlay value) { voiceLayer = value; }

    private boolean over(View key, float x, float y) {
        if (key == null || !key.isShown()) return false;
        Rect visible = new Rect();
        if (!key.getLocalVisibleRect(visible)) return false;
        try { offsetDescendantRectToMyCoords(key, visible); }
        catch (IllegalArgumentException detached) { return false; }
        return x >= visible.left && x < visible.right && y >= visible.top && y < visible.bottom;
    }

    private void end(Contact contact) {
        // Controller and view callbacks can dispatch another DOWN on this same surface.
        if (active != contact) return;
        active = null;
        contact.releaseKey();
        if (active == null && getParent() != null) getParent().requestDisallowInterceptTouchEvent(false);
    }

    private void cancel(Contact contact) {
        try { contact.cancel(VoiceHoldController.CancelReason.POINTER_LOST); }
        finally { end(contact); }
    }

    private boolean down(MotionEvent event) {
        Contact previous = active;
        // UP releases the key, but cannot make its queued DOWN new again.
        if (event.getDownTime() <= lastKeyDown) return true;
        long dispatch = ++dispatchGeneration;
        if (previous != null) cancel(previous);
        if (dispatch != dispatchGeneration || retired) return true;

        float x = event.getX(), y = event.getY();
        boolean deleting = eraser != null && over(eraseKey, x, y);
        View key = deleting ? eraseKey : spaceKey;
        if (!deleting && (controller == null || !over(key, x, y))) return super.dispatchTouchEvent(event);
        if (dispatch != dispatchGeneration || retired) return true;

        Contact contact = new Contact(event, deleting ? eraser : null, deleting ? null : controller);
        lastKeyDown = contact.downTime;
        active = contact;
        boolean accepted;
        if (deleting) {
            contact.eraseToken = contact.erase.down(contact.pointer, event.getRawX(), event.getRawY());
            accepted = contact.eraseToken >= 0;
        } else {
            contact.voiceToken = contact.voice.down(contact.pointer, x, y, event.getEventTime());
            accepted = contact.voiceToken != null || contact.voice.busy();
        }
        if (active != contact) {
            contact.cancel(VoiceHoldController.CancelReason.WINDOW_CHANGED);
            return true;
        }
        if (!accepted) {
            // This DOWN hit the eraser. Keep consuming this contact even
            // when its binding failed. A child click would start a new edit.
            if (deleting) return true;
            active = null;
            return super.dispatchTouchEvent(event);
        }
        if (contact.voiceToken != null) owned = contact.voiceToken;
        contact.pressed = key;
        key.setPressed(true);
        if (active == contact && getParent() != null) getParent().requestDisallowInterceptTouchEvent(true);
        return true;
    }

    private void releaseVoice(Contact contact, float x, float y, long at) {
        VoiceHoldController.Token token = contact.voiceToken;
        VoiceHoldController.State state = contact.voice.state();
        if (state.phase == VoiceHoldController.Phase.HOLDING && token != null && token.equals(state.token)
                && (voiceLayer == null || !voiceLayer.refreshReleaseRegions(token, x, y))) {
            contact.voice.cancel(token, VoiceHoldController.CancelReason.WINDOW_CHANGED);
            return;
        }
        if (active == contact) contact.voice.up(token, contact.pointer, x, y, at);
    }

    private void move(Contact contact, MotionEvent event, int index) {
        boolean deleting = contact.erase != null;
        float dx = deleting ? event.getRawX() - event.getX() : 0;
        float dy = deleting ? event.getRawY() - event.getY() : 0;
        int count = event.getHistorySize();
        for (int i = 0; i <= count && active == contact; ++i) {
            float x = i == count ? event.getX(index) : event.getHistoricalX(index, i);
            float y = i == count ? event.getY(index) : event.getHistoricalY(index, i);
            if (deleting) {
                contact.erase.move(contact.eraseToken, contact.pointer, x + dx, y + dy);
            } else {
                long at = i == count ? event.getEventTime() : event.getHistoricalEventTime(i);
                contact.voice.move(contact.voiceToken, contact.pointer, x, y, at);
            }
        }
    }

    @Override public boolean dispatchTouchEvent(MotionEvent event) {
        if (retired || detached || hidden) return true;
        int action = event.getActionMasked();
        if (action == MotionEvent.ACTION_DOWN) return down(event);
        Contact contact = active;
        if (contact == null) return super.dispatchTouchEvent(event);
        if (event.getDownTime() != contact.downTime) return true;
        switch (action) {
            case MotionEvent.ACTION_CANCEL:
                try { contact.cancel(VoiceHoldController.CancelReason.ACTION_CANCEL); }
                finally { end(contact); }
                break;
            case MotionEvent.ACTION_POINTER_DOWN:
                contact.cancel(VoiceHoldController.CancelReason.MULTI_POINTER);
                contact.releaseKey();
                break;
            case MotionEvent.ACTION_POINTER_UP:
                if (contact.erase != null || event.getPointerId(event.getActionIndex()) == contact.pointer) {
                    contact.cancel(VoiceHoldController.CancelReason.POINTER_LOST);
                    contact.releaseKey();
                }
                break;
            case MotionEvent.ACTION_MOVE:
                int index = event.findPointerIndex(contact.pointer);
                if (index < 0) {
                    contact.cancel(VoiceHoldController.CancelReason.POINTER_LOST);
                    contact.releaseKey();
                } else {
                    move(contact, event, index);
                }
                break;
            case MotionEvent.ACTION_UP:
                try {
                    int last = event.getActionIndex();
                    if (event.getPointerId(last) != contact.pointer) {
                        contact.cancel(VoiceHoldController.CancelReason.POINTER_LOST);
                    } else if (contact.erase != null) {
                        contact.erase.up(contact.eraseToken, contact.pointer, event.getRawX(), event.getRawY());
                    } else {
                        releaseVoice(contact, event.getX(last), event.getY(last), event.getEventTime());
                    }
                } finally {
                    end(contact);
                }
                break;
            default:
                break;
        }
        return true;
    }

    private void cancelWindow() {
        ++dispatchGeneration;
        Contact contact = active;
        VoiceHoldController.Token token = owned;
        owned = null;
        if (controller != null) controller.cancel(token, VoiceHoldController.CancelReason.WINDOW_CHANGED);
        if (contact != null) {
            if (contact.erase != null) contact.erase.cancel(contact.eraseToken);
            end(contact);
        }
    }

    void retire() {
        retired = true;
        cancelWindow();
    }

    @Override protected void onWindowVisibilityChanged(int visibility) {
        hidden = visibility != VISIBLE;
        if (hidden) cancelWindow();
        super.onWindowVisibilityChanged(visibility);
    }

    @Override protected void onAttachedToWindow() {
        detached = false;
        super.onAttachedToWindow();
    }

    @Override protected void onDetachedFromWindow() {
        detached = true;
        cancelWindow();
        super.onDetachedFromWindow();
    }
}
