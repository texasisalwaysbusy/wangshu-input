package org.wangshu.ime;

import android.app.Instrumentation;
import android.content.Context;
import android.content.res.Configuration;
import android.os.Build;
import android.view.View;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.ScrollView;

/** Measures native views using synthetic window configurations. No host or setting changes. */
final class LandscapeViewportChecks {
    private LandscapeViewportChecks() { }

    static String run(Instrumentation test) {
        test.runOnMainSync(() -> {
            checkShortPortrait(test.getTargetContext());
            checkRegularPortrait(test.getTargetContext(), 401);
            checkRegularPortrait(test.getTargetContext(), 800);
            Configuration landscape = new Configuration(test.getTargetContext().getResources().getConfiguration());
            landscape.orientation = Configuration.ORIENTATION_LANDSCAPE;
            landscape.screenHeightDp = 200;
            landscape.screenWidthDp = 560;
            landscape.fontScale = 2.0f;
            Context context = test.getTargetContext().createConfigurationContext(landscape);
            float density = context.getResources().getDisplayMetrics().density;
            int width = Math.round(560 * density);
            int shortParent = Math.round(80 * density);
            int expected = LandscapeKeyboardViewport.maximumHeight(Math.round(200 * density),
                    Math.round(96 * density));
            VoiceHoldTouchSurface surface = new VoiceHoldTouchSurface(context);
            LandscapeKeyboardViewport viewport = new LandscapeKeyboardViewport(context);
            LinearLayout rows = new LinearLayout(context);
            rows.setOrientation(LinearLayout.VERTICAL);
            View last = null;
            for (int index = 0; index < 7; index++) {
                last = new View(context);
                rows.addView(last, new LinearLayout.LayoutParams(-1, Math.round(30 * density)));
            }
            viewport.setKeyboard(rows);
            surface.addView(viewport, new FrameLayout.LayoutParams(-1, -2));
            int widthSpec = View.MeasureSpec.makeMeasureSpec(width, View.MeasureSpec.EXACTLY);
            checkVoiceReview(context, widthSpec, density);
            measure(surface, widthSpec, 0, View.MeasureSpec.UNSPECIFIED);
            require(surface.getMeasuredHeight() == expected, "IME surface obeys height cap");
            ScrollView scroll = (ScrollView) rows.getParent();
            require(rows.getHeight() > scroll.getHeight(), "overflow rows remain in scroll content");
            scroll.scrollTo(0, rows.getHeight());
            require(last != null && last.getBottom() - scroll.getScrollY() == scroll.getHeight(),
                    "last row can scroll fully into the viewport");
            measure(surface, widthSpec, shortParent, View.MeasureSpec.AT_MOST);
            require(surface.getMeasuredHeight() == shortParent, "smaller parent constraint is honored");

            VoiceHoldOverlay overlay = new VoiceHoldOverlay(context);
            viewport.setVoiceLayer(overlay);
            measure(surface, widthSpec, 0, View.MeasureSpec.UNSPECIFIED);
            require(overlay.getParent() == viewport && scroll.getVisibility() == View.GONE
                    && overlay.getHeight() == expected, "voice is outside the key scroll and fits current budget");
            measure(surface, widthSpec, shortParent, View.MeasureSpec.AT_MOST);
            require(overlay.getHeight() == shortParent && surface.getHeight() == shortParent,
                    "voice follows a smaller parent without a fixed-height scroll layer");
            if (Build.VERSION.SDK_INT >= 30) LandscapeViewportModernInsets.check(viewport, surface, overlay,
                    widthSpec, shortParent, density);
            checkShortVoice(surface, overlay, widthSpec, density);
            viewport.setVoiceLayer(null);
            measure(surface, widthSpec, 0, View.MeasureSpec.UNSPECIFIED);
            require(overlay.getParent() == null && scroll.getVisibility() == View.VISIBLE && scroll.getHeight() > 0,
                    "leaving voice restores the scrolling keys");
        });
        return "PASS short portrait and landscape caps, key scrolling, large-font voice actions, and return to keys\n";
    }

    private static void checkVoiceReview(Context context, int width, float density) {
        LandscapeKeyboardViewport viewport = new LandscapeKeyboardViewport(context);
        LinearLayout rows = new LinearLayout(context);
        rows.setOrientation(LinearLayout.VERTICAL);
        rows.addView(new View(context), new LinearLayout.LayoutParams(-1, Math.round(68 * density)));
        LinearLayout panel = new LinearLayout(context);
        panel.setOrientation(LinearLayout.VERTICAL);
        panel.addView(new View(context), new LinearLayout.LayoutParams(-1, Math.round(55 * density)));
        View actions = new View(context);
        int row = Math.round(30 * density);
        panel.addView(actions, new LinearLayout.LayoutParams(-1, row));
        rows.addView(panel);
        rows.addView(new View(context), new LinearLayout.LayoutParams(-1, 4 * row));
        viewport.setKeyboard(rows);
        ScrollView scroll = (ScrollView) rows.getParent();

        int cap = Math.round(96 * density);
        viewport.revealVoiceReview(panel, actions, 1);
        measure(viewport, width, cap, View.MeasureSpec.AT_MOST);
        require(scroll.getHeight() == cap && panel.getTop() >= scroll.getScrollY()
                        && panel.getBottom() <= scroll.getScrollY() + cap,
                "show the review and actions without expanding the keyboard");
        measure(viewport, width, 2 * row, View.MeasureSpec.AT_MOST);
        int top = panel.getTop() + actions.getTop() - scroll.getScrollY();
        require(actions.getHeight() == row && top >= 0 && top + row <= scroll.getHeight(),
                "a smaller parent still shows the full action row");
        panel.setVisibility(View.GONE);
        measure(viewport, width, cap, View.MeasureSpec.AT_MOST);
        require(scroll.getScrollY() == 0, "dismissing an automatic reveal restores the keys");

        panel.setVisibility(View.VISIBLE);
        viewport.revealVoiceReview(panel, actions, 1);
        measure(viewport, width, cap, View.MeasureSpec.AT_MOST);
        require(scroll.getScrollY() > 0, "a reopened review can be revealed again");
        scroll.scrollTo(0, rows.getHeight());
        int manual = scroll.getScrollY();
        rows.removeView(panel);
        rows.addView(panel, 1);
        viewport.revealVoiceReview(panel, actions, 1);
        measure(viewport, width, cap, View.MeasureSpec.AT_MOST);
        require(scroll.getScrollY() == manual, "rebuilding a draft respects manual scrolling");
        rows.removeView(panel);
        rows.addView(panel, 1);
        viewport.revealVoiceReview(panel, actions, 2);
        measure(viewport, width, cap, View.MeasureSpec.AT_MOST);
        require(panel.getTop() >= scroll.getScrollY() && panel.getBottom() <= scroll.getScrollY() + cap,
                "a replacement draft is independently revealed");
    }

    private static void checkShortVoice(View surface, VoiceHoldOverlay overlay, int width, float density) {
        String preview = "A long synthetic preview with no microphone or editor writes";
        int actionHeight = Math.round(48 * density);
        overlay.setState(new VoiceHoldController.State(VoiceHoldController.Phase.HOLDING, null,
                VoiceHoldController.Target.CENTER, preview, "等待", "换行", false));
        measure(surface, width, Math.round(64 * density), View.MeasureSpec.AT_MOST);
        View left = VoiceHoldChecks.find(overlay, "撤回");
        View right = VoiceHoldChecks.find(overlay, "换行");
        require(left != null && right != null && left.getHeight() >= actionHeight && right.getHeight() >= actionHeight,
                "holding targets keep their space under a large-font preview");
        overlay.setState(new VoiceHoldController.State(VoiceHoldController.Phase.WAITING_RESULT, null,
                VoiceHoldController.Target.RIGHT_ACTION, preview, "等待", "换行", false));
        measure(surface, width, Math.round(52 * density), View.MeasureSpec.AT_MOST);
        View cancel = VoiceHoldChecks.find(overlay, "取消本次语音");
        int contentBottom = overlay.getHeight() - overlay.getPaddingBottom();
        int expected = Math.min(actionHeight, contentBottom - overlay.getPaddingTop());
        require(cancel != null && cancel.getVisibility() == View.VISIBLE && cancel.getHeight() == expected
                        && cancel.getBottom() <= contentBottom,
                "waiting cancel button remains entirely in the measured surface");
    }

    private static void checkShortPortrait(Context target) {
        Configuration portrait = new Configuration(target.getResources().getConfiguration());
        portrait.orientation = Configuration.ORIENTATION_PORTRAIT;
        portrait.screenWidthDp = 320;
        portrait.screenHeightDp = 330;
        Context context = target.createConfigurationContext(portrait);
        require(LandscapeKeyboardViewport.usesCompactLayout(context.getResources().getConfiguration()),
                "short portrait chooses the bounded layout");
        float density = context.getResources().getDisplayMetrics().density;
        LandscapeKeyboardViewport viewport = new LandscapeKeyboardViewport(context);
        LinearLayout rows = new LinearLayout(context);
        rows.setOrientation(LinearLayout.VERTICAL);
        rows.addView(new View(context), new LinearLayout.LayoutParams(-1, Math.round(48 * density)));
        View last = new View(context);
        for (int index = 0; index < 5; index++) {
            rows.addView(index == 4 ? last : new View(context),
                    new LinearLayout.LayoutParams(-1, Math.round(30 * density)));
        }
        rows.setPadding(0, Math.round(3 * density), 0, Math.round(3 * density));
        viewport.setKeyboard(rows);
        int width = View.MeasureSpec.makeMeasureSpec(Math.round(320 * density), View.MeasureSpec.EXACTLY);
        measure(viewport, width, 0, View.MeasureSpec.UNSPECIFIED);
        int editorHeight = Math.round(330 * density) - viewport.getMeasuredHeight();
        require(editorHeight >= Math.round(96 * density), "short portrait reserves the editor height");
        ScrollView scroll = (ScrollView) rows.getParent();
        require(rows.getHeight() > scroll.getHeight(), "bottom controls remain in the scroll content");
        scroll.scrollTo(0, rows.getHeight());
        require(last.getTop() >= scroll.getScrollY()
                        && last.getBottom() <= scroll.getScrollY() + scroll.getHeight(),
                "short portrait can reveal the entire bottom row");
        portrait.screenHeightDp = 401;
        require(!LandscapeKeyboardViewport.usesCompactLayout(portrait), "ordinary portrait keeps its regular layout");
    }

    private static void checkRegularPortrait(Context target, int heightDp) {
        Configuration portrait = new Configuration(target.getResources().getConfiguration());
        portrait.orientation = Configuration.ORIENTATION_PORTRAIT;
        portrait.screenWidthDp = 360;
        portrait.screenHeightDp = heightDp;
        Context context = target.createConfigurationContext(portrait);
        require(!LandscapeKeyboardViewport.usesCompactLayout(context.getResources().getConfiguration()),
                "regular portrait keeps full-size controls");
        float density = context.getResources().getDisplayMetrics().density;
        int available = Math.round(heightDp * density);
        int width = View.MeasureSpec.makeMeasureSpec(Math.round(360 * density), View.MeasureSpec.EXACTLY);
        LandscapeKeyboardViewport viewport = new LandscapeKeyboardViewport(context);
        LinearLayout rows = new LinearLayout(context);
        rows.setOrientation(LinearLayout.VERTICAL);
        View last = null;
        // Toolbar, candidates, four full-size rows and voice review text and buttons.
        for (int i = 0; i < 8; i++) {
            last = new View(context);
            rows.addView(last, new LinearLayout.LayoutParams(-1, Math.round((i == 6 ? 90 : 48) * density)));
        }
        viewport.setKeyboard(rows);
        measure(viewport, width, 0, View.MeasureSpec.UNSPECIFIED);
        ScrollView scroll = (ScrollView) rows.getParent();
        int naturalHeight = rows.getHeight();
        int expected = Math.min(naturalHeight, available - Math.round(96 * density));
        require(scroll.getHeight() == expected && viewport.getHeight() == expected,
                "review and regular keys share the available budget");
        require(scroll.shouldDelayChildPressedState() == (naturalHeight > expected),
                "a fitting keyboard does not delay presses");
        scroll.scrollTo(0, naturalHeight);
        require(last.getBottom() - scroll.getScrollY() == expected, "last full-size row reachable");
        VoiceHoldOverlay overlay = new VoiceHoldOverlay(context);
        viewport.setVoiceLayer(overlay);
        measure(viewport, width, 0, View.MeasureSpec.UNSPECIFIED);
        require(overlay.getHeight() == expected, "voice stays in the previous keyboard footprint");
        viewport.setVoiceLayer(null);
        measure(viewport, width, Math.round(160 * density), View.MeasureSpec.AT_MOST);
        require(viewport.getHeight() == Math.round(160 * density), "smaller portrait parent respected");
    }

    static void measure(View view, int width, int height, int mode) {
        view.measure(width, View.MeasureSpec.makeMeasureSpec(height, mode));
        view.layout(0, 0, view.getMeasuredWidth(), view.getMeasuredHeight());
    }

    static void require(boolean value, String label) {
        if (!value) throw new AssertionError(label);
    }
}
