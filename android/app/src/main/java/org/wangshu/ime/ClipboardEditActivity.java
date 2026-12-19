package org.wangshu.ime;
import android.app.*;
import android.content.*;
import android.os.*;
import android.view.*;
import android.widget.*;
import java.nio.charset.StandardCharsets;
import java.security.MessageDigest;
import java.security.NoSuchAlgorithmException;

/** Separate normal editor so keyboard keys never edit the previous host by mistake. */
public final class ClipboardEditActivity extends Activity {
    private static final String REVIEWED_ENTRY = "reviewedEntry";
    private static final String STALE_DRAFT = "历史条目已改变或无法核对。草稿已保留，请重新打开条目后核对。";
    private EditText draft;
    private String heldDraft;
    private byte[] reviewedEntry;
    private FrameLayout saveSlot;
    private Runnable saveDraft;
    private Button foregroundSave;
    private boolean saving;

    @Override public android.content.SharedPreferences getSharedPreferences(String name,int mode){return AppPreferences.managed(name)?AppPreferences.open(this,name):super.getSharedPreferences(name,mode);}

    private int retentionDays() throws java.io.IOException {
        try {
            if (AppPreferences.writable(this))
                return getSharedPreferences("clipboard", 0).getInt("days", 7);
        } catch (ClassCastException | IllegalStateException unavailable) {
            // Never fall back to a longer retention period when the policy cannot be read.
        }
        throw new java.io.IOException("无法核对剪贴板保存期限，请检查设置后再试。");
    }

    private int dp(int n){return Math.round(n*getResources().getDisplayMetrics().density);}
    @Override public void onCreate(Bundle state) {
        super.onCreate(state);
        String id = getIntent().getStringExtra("id");
        if (state != null) {
            reviewedEntry = state.getByteArray(REVIEWED_ENTRY);
            heldDraft = state.getString("draft", null);
            // Older versions saved even untouched source text. Never carry it
            // into a conflict or a screen waiting for the policy to recover.
            if (matchesReview(id, heldDraft)) heldDraft = null;
        }
        openEditor(id, state == null);
    }

    private boolean matchesReview(String id, String value) {
        return reviewedEntry != null && id != null && value != null
                && MessageDigest.isEqual(reviewedEntry, entryDigest(id, value));
    }

    private void openEditor(String id, boolean fresh) {
        final String original;
        try {
            original = ClipboardStore.get(this).textForEdit(id, retentionDays());
        } catch (java.io.IOException | RuntimeException failure) {
            if (heldDraft != null && reviewedEntry != null) showDeferred(id);
            else unavailable(failure);
            return;
        }
        if (original == null) {
            heldDraft = null;
            unavailable(null);
            return;
        }
        if (fresh) reviewedEntry = entryDigest(id, original);
        boolean canSave = matchesReview(id, original);
        if (!canSave && heldDraft == null) {
            unavailable(null);
            return;
        }
        LinearLayout panel = editorPanel();
        TextView title=new TextView(this);title.setText("编辑历史条目");title.setTextSize(24);title.setTextColor(getColor(R.color.ink));panel.addView(title);TextView info=new TextView(this);info.setText("只修改这条历史，保留系统当前剪贴板及其他条目。");info.setTextColor(getColor(R.color.muted));panel.addView(info);EditText input=new VoiceEditText(this);input.setContentDescription("剪贴板历史内容");input.setText(heldDraft==null?original:heldDraft);heldDraft=null;input.setMinLines(4);input.setMaxLines(12);input.setGravity(Gravity.TOP);panel.addView(input,new LinearLayout.LayoutParams(-1,-2));draft=input;
        if (!canSave) input.setError(STALE_DRAFT);
        saveSlot=new FrameLayout(this);
        saveDraft=()->{
            Button owner=foregroundSave;
            if(!canSave){
                input.setError(STALE_DRAFT);
                return;
            }
            try{
                ClipboardStore history = ClipboardStore.get(this);
                history.edit(id, original, input.getText().toString(), retentionDays());
            } catch (ClipboardStore.StaleEntryException stale) {
                if (foregroundSave == owner && !isFinishing() && !isDestroyed())
                    input.setError("条目已到期或改变。草稿已保留，请重新打开历史后核对。");
                return;
            }catch(java.io.IOException e){
                if(foregroundSave==owner&&!isFinishing()&&!isDestroyed())input.setError(e.getMessage());
                return;
            }
            foregroundSave=null;
            try{
                Object keyboard=getSystemService(INPUT_METHOD_SERVICE);
                if(keyboard instanceof android.view.inputmethod.InputMethodManager)
                    ((android.view.inputmethod.InputMethodManager)keyboard).hideSoftInputFromWindow(input.getWindowToken(),0);
            }finally{
                finish();
            }
        };
        panel.addView(saveSlot,new LinearLayout.LayoutParams(-1,dp(56)));Button cancel=new Button(this);cancel.setText("取消");KeyboardSkin.key(this,cancel,false);cancel.setOnClickListener(v->finish());panel.addView(cancel,new LinearLayout.LayoutParams(-1,dp(48)));
    }

    private void unavailable(Exception failure) {
        new AlertDialog.Builder(this).setTitle("条目暂不可编辑")
            .setMessage(failure instanceof ClipboardStore.UnconfirmedSaveException ? failure.getMessage()
                : "条目可能已到期、被删除或无法核对。请重新打开历史面板。")
            .setPositiveButton("返回", (dialog, which) -> finish())
            .setOnCancelListener(dialog -> finish()).show();
    }

    private LinearLayout editorPanel() {
        LinearLayout panel = new LinearLayout(this);
        panel.setOrientation(LinearLayout.VERTICAL);
        panel.setPadding(dp(20), dp(20), dp(20), dp(20));
        panel.setBackgroundColor(getColor(R.color.paper));
        ScrollView scroll = new ScrollView(this);
        scroll.setFillViewport(true);
        scroll.addView(panel);
        if (Build.VERSION.SDK_INT >= 30) scroll.setOnApplyWindowInsetsListener((view, insets) -> {
            android.graphics.Insets bars = insets.getInsets(WindowInsets.Type.systemBars()
                    | WindowInsets.Type.displayCutout());
            android.graphics.Insets ime = insets.getInsets(WindowInsets.Type.ime());
            view.setPadding(bars.left, bars.top, bars.right, Math.max(bars.bottom, ime.bottom));
            return insets;
        });
        setContentView(scroll);
        ThemeBars.navigation(this, getWindow());
        return panel;
    }

    private void showDeferred(String id) {
        LinearLayout panel = editorPanel();
        TextView notice = new TextView(this);
        notice.setTextColor(getColor(R.color.ink));
        notice.setText("条目已到期或暂时无法核对。草稿暂时隐藏，请检查保存期限后重试。退出将放弃草稿。");
        panel.addView(notice);
        saveSlot = new FrameLayout(this);
        panel.addView(saveSlot, new LinearLayout.LayoutParams(-1, dp(56)));
        Button cancel = new Button(this);
        cancel.setText("放弃草稿");
        KeyboardSkin.key(this, cancel, false);
        FrameLayout owner = saveSlot;
        cancel.setOnClickListener(v -> {
            if (saveSlot == owner && foregroundSave != null && !saving) finish();
        });
        panel.addView(cancel, new LinearLayout.LayoutParams(-1, dp(48)));
        saveDraft = () -> {
            foregroundSave = null;
            saveSlot = null;
            openEditor(id, false);
            bindAction();
        };
    }

    private static byte[] entryDigest(String id, String text) {
        try {
            MessageDigest digest = MessageDigest.getInstance("SHA-256");
            digest.update(id.getBytes(StandardCharsets.UTF_8));
            digest.update((byte) 0);
            return digest.digest(text.getBytes(StandardCharsets.UTF_8));
        } catch (NoSuchAlgorithmException unavailable) {
            throw new IllegalStateException("SHA-256 unavailable", unavailable);
        }
    }

    @Override protected void onResume(){
        super.onResume();
        bindAction();
    }

    private void bindAction() {
        if(saveSlot==null)return;
        // An event queued for a previous button must not reach this foreground session.
        Button save=new Button(this);
        save.setText(draft == null ? "重新核对" : "保存条目");
        KeyboardSkin.key(this,save,false);
        foregroundSave=save;
        save.setOnClickListener(view->{
            if(foregroundSave!=save||saving||isFinishing()||isDestroyed())return;
            saving=true;
            try{
                saveDraft.run();
            }finally{
                saving=false;
            }
        });
        saveSlot.removeAllViews();
        saveSlot.addView(save,new FrameLayout.LayoutParams(-1,-1));
    }

    @Override protected void onPause(){
        foregroundSave=null;
        super.onPause();
    }

    @Override protected void onSaveInstanceState(Bundle out) {
        String value = draft == null ? heldDraft : draft.getText().toString();
        if (value != null) {
            if (!matchesReview(getIntent().getStringExtra("id"), value)) out.putString("draft", value);
            if (reviewedEntry != null) out.putByteArray(REVIEWED_ENTRY, reviewedEntry);
        }
        super.onSaveInstanceState(out);
    }
}
