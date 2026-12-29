package org.wangshu.ime;

import android.content.Context;
import android.content.res.Configuration;
import android.graphics.Insets;
import android.os.Build;
import android.view.View;
import android.view.ViewTreeObserver;
import android.view.WindowInsets;
import android.widget.FrameLayout;
import android.widget.ScrollView;

import java.lang.ref.WeakReference;

/** Bound the IME window independently of the key size and the active panel. */
final class LandscapeKeyboardViewport extends FrameLayout {
    // Six regular rows and a 96 dp editor need about 390 dp before optional content.
    private static final int COMPACT_HEIGHT_DP = 400;
    private final ScrollView keyboard;
    private int verticalSystemInsets;
    private View voiceLayer;
    private int voiceContentHeight;
    private ReviewPosition review;
    private ViewTreeObserver visibilityTree;
    private final ViewTreeObserver.OnGlobalLayoutListener retryVisibility = this::retryReview;

    LandscapeKeyboardViewport(Context context) {
        super(context);
        keyboard = new ScrollView(context) {
            @Override public boolean shouldDelayChildPressedState() {
                return canScrollVertically(-1) || canScrollVertically(1);
            }
        };
        keyboard.setOverScrollMode(OVER_SCROLL_NEVER);
        keyboard.setVerticalScrollBarEnabled(true);
        addView(keyboard, new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT));
    }

    void setKeyboard(View rows) {
        keyboard.addView(rows, new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT));
    }

    void setVoiceLayer(View layer) {
        if (layer == voiceLayer) return;
        if (voiceLayer != null) removeView(voiceLayer);
        if (layer != null && voiceLayer == null) {
            // Holding space must not expand a regular keyboard to fill a tall window.
            float density = getResources().getDisplayMetrics().density;
            voiceContentHeight = Math.max(keyboard.getHeight(), Math.round(226 * density));
        }
        voiceLayer = layer;
        keyboard.setVisibility(layer == null ? VISIBLE : GONE);
        if (layer != null) addView(layer, new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.MATCH_PARENT));
        requestApplyInsets();
    }

    // Rebuilds can replace both views without changing the draft. Store
    // only the scroll position and weak handles to the current layout.
    private static final class ReviewPosition {
        final long revision;
        final WeakReference<View> panel;
        final WeakReference<View> actions;
        int returnY = -1;
        int placedY;
        boolean userScrolled;

        ReviewPosition(View panel, View actions, long revision, int y, ReviewPosition previous) {
            this.panel = new WeakReference<>(panel);
            this.actions = new WeakReference<>(actions);
            this.revision = revision;
            placedY = y;
            if (previous != null) {
                boolean moved = previous.userScrolled || previous.placedY != y;
                if (!moved) returnY = previous.returnY;
                userScrolled = moved && revision == previous.revision;
            }
        }
    }

    void revealVoiceReview(View panel, View actions, long revision) {
        if (!usesCompactLayout(getResources().getConfiguration())) return;
        waitForVisibility(false);
        review = new ReviewPosition(panel, actions, revision, keyboard.getScrollY(), review);
        requestLayout();
    }

    // An invisible child can become visible without another layout. Only
    // watch while waiting, and unhook from the same tree on replacement.
    private void waitForVisibility(boolean wait) {
        if (wait && visibilityTree == null) {
            visibilityTree = getViewTreeObserver();
            visibilityTree.addOnGlobalLayoutListener(retryVisibility);
        } else if (!wait && visibilityTree != null) {
            if (visibilityTree.isAlive()) visibilityTree.removeOnGlobalLayoutListener(retryVisibility);
            visibilityTree = null;
        }
    }

    private void retryReview() {
        if (visibilityTree != null && review != null) positionReview(review, keyboard.getScrollY());
    }

    @Override protected void onVisibilityChanged(View changedView, int visibility) {
        super.onVisibilityChanged(changedView, visibility);
        if (visibility == VISIBLE) retryReview();
    }

    @Override protected void onWindowVisibilityChanged(int visibility) {
        super.onWindowVisibilityChanged(visibility);
        if (visibility == VISIBLE) retryReview();
    }

    @Override protected void onDetachedFromWindow() {
        waitForVisibility(false);
        super.onDetachedFromWindow();
    }

    @Override protected void onLayout(boolean changed, int left, int top, int right, int bottom) {
        ReviewPosition request = review;
        int previousY = keyboard.getScrollY();
        super.onLayout(changed, left, top, right, bottom);
        if (request != null && request == review) positionReview(request, previousY);
    }

    private void positionReview(ReviewPosition request, int previousY) {
        if (!usesCompactLayout(getResources().getConfiguration())) {
            waitForVisibility(false);
            review = null;
            return;
        }
        View rows = keyboard.getChildAt(0);
        View panel = request.panel.get();
        View actions = request.actions.get();
        int height = keyboard.getHeight() - keyboard.getPaddingTop() - keyboard.getPaddingBottom();
        int y = keyboard.getScrollY();
        // The only expected scroll during layout is a clamp to the new
        // extent of the single, margin-free child. Respect any other move.
        int limit = rows == null ? 0 : Math.max(0, rows.getHeight() - height);
        if (previousY != request.placedY || y != Math.min(previousY, limit)) request.userScrolled = true;
        if (voiceLayer != null || rows == null || panel == null || actions == null
                || panel.getParent() != rows || actions.getParent() != panel
                || panel.getVisibility() == GONE || actions.getVisibility() == GONE) {
            waitForVisibility(false);
            review = null;
            if (!request.userScrolled && request.returnY >= 0) keyboard.scrollTo(0, request.returnY);
            return;
        }

        request.placedY = y;
        boolean hidden = isAttachedToWindow() && (getWindowVisibility() != VISIBLE || !actions.isShown());
        waitForVisibility(hidden && !request.userScrolled);
        if (hidden || request.userScrolled || height <= 0 || actions.getHeight() <= 0) return;
        if (request.returnY < 0) request.returnY = y;
        int start = rows.getTop() + panel.getTop() - keyboard.getPaddingTop();
        int end = start + actions.getBottom();
        // Prefer the controls, then as much transcript as fits. If the
        // whole panel fits, move just enough to bring both edges in view.
        int target = Math.max(end - height, Math.min(y, start));
        if (height < actions.getHeight()) target = end - (height + actions.getHeight()) / 2;
        // Scrolling can synchronously retire or replace the active review.
        request.placedY = target;
        if (target != y) keyboard.scrollTo(0, target);
    }

    static boolean usesCompactLayout(Configuration configuration) {
        return configuration.orientation == Configuration.ORIENTATION_LANDSCAPE
                || (configuration.screenHeightDp > 0 && configuration.screenHeightDp <= COMPACT_HEIGHT_DP);
    }

    static boolean configurationIncludesInsets(int sdk, int targetSdk) {
        return sdk >= 35 && targetSdk >= 35;
    }

    static int usableHeight(int configuredHeight, int displayHeight, int systemInsets, boolean includesInsets) {
        if (configuredHeight > 0) return Math.max(0, configuredHeight - (includesInsets ? systemInsets : 0));
        return Math.max(0, displayHeight - systemInsets);
    }

    static int maximumHeight(int usable, int minimumEditorHeight) {
        int editorHeight = Math.max(usable - (int) (usable * 3L / 5),
                Math.min(minimumEditorHeight, usable / 2));
        return usable - editorHeight;
    }

    @Override public WindowInsets onApplyWindowInsets(WindowInsets insets) {
        int reserved;
        if (Build.VERSION.SDK_INT >= 30) {
            Insets bars = insets.getInsets(WindowInsets.Type.systemBars() | WindowInsets.Type.displayCutout());
            Insets edges = insets.getInsets(WindowInsets.Type.navigationBars() | WindowInsets.Type.displayCutout());
            reserved = bars.top + bars.bottom;
            if (getPaddingLeft() != edges.left || getPaddingRight() != edges.right || getPaddingBottom() != edges.bottom)
                setPadding(edges.left, 0, edges.right, edges.bottom);
        } else {
            reserved = insets.getSystemWindowInsetTop() + insets.getSystemWindowInsetBottom();
        }
        if (reserved != verticalSystemInsets) {
            verticalSystemInsets = reserved;
            requestLayout();
        }
        return super.onApplyWindowInsets(insets);
    }

    @Override protected void onMeasure(int widthSpec, int heightSpec) {
        int screenDp = getResources().getConfiguration().screenHeightDp;
        float density = getResources().getDisplayMetrics().density;
        int usable = usableHeight(Math.round(screenDp * density), getResources().getDisplayMetrics().heightPixels,
                verticalSystemInsets, configurationIncludesInsets(Build.VERSION.SDK_INT,
                getContext().getApplicationInfo().targetSdkVersion));
        int minimumEditor = Math.round(96 * density);
        boolean compact = usesCompactLayout(getResources().getConfiguration());
        int limit = compact ? maximumHeight(usable, minimumEditor)
                : usable - Math.min(minimumEditor, usable / 2);
        if (voiceLayer != null && !compact) limit = Math.min(limit, voiceContentHeight);
        // The bottom padding sits outside the available content height.
        limit += Math.min(getPaddingBottom(), verticalSystemInsets);
        if (MeasureSpec.getMode(heightSpec) != MeasureSpec.UNSPECIFIED) {
            limit = Math.min(limit, MeasureSpec.getSize(heightSpec));
        }
        int mode = voiceLayer != null ? MeasureSpec.EXACTLY : MeasureSpec.AT_MOST;
        super.onMeasure(widthSpec, MeasureSpec.makeMeasureSpec(limit, mode));
    }
}
