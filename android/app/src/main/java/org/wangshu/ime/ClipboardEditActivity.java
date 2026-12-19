package org.wangshu.ime;
import android.app.*;
import android.content.*;
import android.os.*;
import android.view.*;
import android.widget.*;
import org.json.*;
import java.nio.charset.StandardCharsets;
import java.security.MessageDigest;
import java.security.NoSuchAlgorithmException;

/** Separate normal editor so keyboard keys never edit the previous host by mistake. */
public final class ClipboardEditActivity extends Activity {
    private static final String REVIEWED_ENTRY = "reviewedEntry";
    private static final String STALE_DRAFT = "历史条目已改变或无法核对。草稿已保留，请重新打开条目后核对。";
    private EditText draft;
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
    @Override public void onCreate(Bundle state){super.onCreate(state);String id=getIntent().getStringExtra("id");try{JSONArray rows=ClipboardStore.get(this).list(System.currentTimeMillis(),retentionDays());String found=null;for(int i=0;i<rows.length();i++)if(rows.getJSONObject(i).getString("id").equals(id))found=rows.getJSONObject(i).getString("text");if(found==null)throw new java.io.IOException("条目不存在");final String original=found;
        byte[] currentEntry = entryDigest(id, original);
        reviewedEntry = state == null ? currentEntry : state.getByteArray(REVIEWED_ENTRY);
        boolean canSave = reviewedEntry != null && MessageDigest.isEqual(reviewedEntry, currentEntry);
        LinearLayout panel=new LinearLayout(this);panel.setOrientation(LinearLayout.VERTICAL);panel.setPadding(dp(20),dp(20),dp(20),dp(20));panel.setBackgroundColor(getColor(R.color.paper));ScrollView scroll=new ScrollView(this);scroll.setFillViewport(true);scroll.addView(panel);if(Build.VERSION.SDK_INT>=30)scroll.setOnApplyWindowInsetsListener((v,insets)->{android.graphics.Insets bars=insets.getInsets(WindowInsets.Type.systemBars()|WindowInsets.Type.displayCutout());android.graphics.Insets ime=insets.getInsets(WindowInsets.Type.ime());v.setPadding(bars.left,bars.top,bars.right,Math.max(bars.bottom,ime.bottom));return insets;});setContentView(scroll);
        TextView title=new TextView(this);title.setText("编辑历史条目");title.setTextSize(24);title.setTextColor(getColor(R.color.ink));panel.addView(title);TextView info=new TextView(this);info.setText("只修改这条历史，保留系统当前剪贴板及其他条目。");info.setTextColor(getColor(R.color.muted));panel.addView(info);EditText input=new VoiceEditText(this);input.setContentDescription("剪贴板历史内容");input.setText(state==null?original:state.getString("draft",original));input.setMinLines(4);input.setMaxLines(12);input.setGravity(Gravity.TOP);panel.addView(input,new LinearLayout.LayoutParams(-1,-2));draft=input;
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
        panel.addView(saveSlot,new LinearLayout.LayoutParams(-1,dp(56)));Button cancel=new Button(this);cancel.setText("取消");KeyboardSkin.key(this,cancel,false);cancel.setOnClickListener(v->finish());panel.addView(cancel,new LinearLayout.LayoutParams(-1,dp(48)));ThemeBars.navigation(this,getWindow());
    }catch(Exception e){new AlertDialog.Builder(this).setTitle("条目暂不可编辑").setMessage(e instanceof ClipboardStore.UnconfirmedSaveException?e.getMessage():"条目可能已到期或改变，原数据保留，请重新打开历史面板。").setPositiveButton("返回",(d,w)->finish()).setOnCancelListener(d->finish()).show();}}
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
        if(saveSlot==null)return;
        // An event queued for a previous button must not reach this foreground session.
        Button save=new Button(this);
        save.setText("保存条目");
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
        if (draft != null) {
            out.putString("draft", draft.getText().toString());
            if (reviewedEntry != null) out.putByteArray(REVIEWED_ENTRY, reviewedEntry);
        }
        super.onSaveInstanceState(out);
    }
}
