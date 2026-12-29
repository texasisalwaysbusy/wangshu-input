package org.wangshu.ime;

import android.content.Context;
import android.view.Gravity;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.View;
import android.widget.HorizontalScrollView;
import android.widget.LinearLayout;

/** The horizontal pinyin strip only. Never stores editor text or candidate values. */
final class CandidateScrollPosition extends HorizontalScrollView {
    final LinearLayout buttons;
    private boolean interacted;
    private boolean layingOut;
    private boolean empty = true;

    CandidateScrollPosition(Context context) {
        super(context);
        setHorizontalScrollBarEnabled(false);
        buttons = new LinearLayout(context);
        buttons.setGravity(Gravity.CENTER);
        addView(buttons);
    }

    static boolean renew(boolean interacted, boolean changed, boolean wasEmpty, boolean empty) {
        return interacted && (changed || wasEmpty != empty);
    }

    /** Call after resolving the actual page, before installing new buttons. */
    CandidateScrollPosition forGroup(LinearLayout parent, boolean changed, boolean nowEmpty) {
        boolean replace = renew(interacted, changed, empty, nowEmpty);
        empty = nowEmpty;
        if (!replace || parent == null || getParent() != parent) return this;

        CandidateScrollPosition fresh = new CandidateScrollPosition(getContext());
        fresh.empty = nowEmpty;
        fresh.setVisibility(getVisibility());
        return fresh;
    }

    // The owner must already point to this fresh strip. A callback from the
    // old view's detachment can synchronously render a newer page.
    void replace(LinearLayout parent, CandidateScrollPosition previous) {
        int slot = parent.indexOfChild(previous);
        parent.addView(this, slot, previous.getLayoutParams());
        // A fling or an unfinished gesture remains bound to the old subtree.
        parent.removeView(previous);
    }

    static int start(boolean rtl, int width, int padding, int content) {
        return rtl ? Math.max(0, content - Math.max(0, width - padding)) : 0;
    }

    @Override protected void onLayout(boolean changed, int left, int top, int right, int bottom) {
        layingOut = true;
        try {
            super.onLayout(changed, left, top, right, bottom);
            if (interacted || buttons.hasFocus()) return;
            // Follow the logical first item while untouched, including RTL width
            // changes. Do this in layout, never in a delayed callback.
            int x = start(buttons.getLayoutDirection() == View.LAYOUT_DIRECTION_RTL,
                    getWidth(), getPaddingLeft() + getPaddingRight(), buttons.getWidth());
            if (x != getScrollX()) scrollTo(x, 0);
        } finally {
            layingOut = false;
        }
    }

    @Override protected void onScrollChanged(int x, int y, int oldX, int oldY) {
        if (!layingOut && x != oldX) interacted = true;
        super.onScrollChanged(x, y, oldX, oldY);
    }

    @Override public boolean dispatchTouchEvent(MotionEvent event) {
        interacted = true;
        return super.dispatchTouchEvent(event);
    }

    @Override public boolean dispatchGenericMotionEvent(MotionEvent event) {
        if (event.getActionMasked() == MotionEvent.ACTION_SCROLL) interacted = true;
        return super.dispatchGenericMotionEvent(event);
    }

    @Override public boolean dispatchKeyEvent(KeyEvent event) {
        interacted = true;
        return super.dispatchKeyEvent(event);
    }

    @Override public void fling(int velocityX) {
        interacted = true;
        super.fling(velocityX);
    }
}
