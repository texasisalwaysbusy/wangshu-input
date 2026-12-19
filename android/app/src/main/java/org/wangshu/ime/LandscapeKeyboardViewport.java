package org.wangshu.ime;

import android.content.Context;
import android.content.res.Configuration;
import android.graphics.Insets;
import android.os.Build;
import android.view.View;
import android.view.WindowInsets;
import android.widget.FrameLayout;
import android.widget.ScrollView;

/** Bound the IME window independently of the key size and the active panel. */
final class LandscapeKeyboardViewport extends FrameLayout {
    // Six regular rows and a 96 dp editor need about 390 dp before optional content.
    private static final int COMPACT_HEIGHT_DP = 400;
    private final ScrollView keyboard;
    private int verticalSystemInsets;
    private View voiceLayer;
    private int voiceContentHeight;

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
