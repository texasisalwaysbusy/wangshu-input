package org.wangshu.ime;

import android.app.*;
import android.content.*;
import android.os.*;
import android.view.*;
import android.widget.*;

/** Explicit consent and retention controls; no automatic enablement. */
public final class ClipboardSettingsActivity extends Activity {
    @Override public android.content.SharedPreferences getSharedPreferences(String name,int mode){return AppPreferences.managed(name)?AppPreferences.open(this,name):super.getSharedPreferences(name,mode);}

    private int dp(int value){return Math.round(value*getResources().getDisplayMetrics().density);}
    private void error(){new AlertDialog.Builder(this).setTitle("操作未完成").setMessage("未能保存设置或历史文件，请检查本机存储空间。原文件不会重置。").setPositiveButton("知道了",null).show();}
    private void saveConsent(SharedPreferences preferences,Switch toggle,boolean enabled){
        boolean saved=preferences.edit().putBoolean("enabled",enabled).commit();
        toggle.setChecked(preferences.getBoolean("enabled",false));
        if(!saved)new AlertDialog.Builder(this).setTitle("记录许可未确认")
            .setMessage("本进程已暂停剪贴板记录。已有历史保留，重启应用及输入法后请重新核对。")
            .setPositiveButton("知道了",null).show();
    }
    private void error(java.io.IOException e){
        if(e instanceof ClipboardStore.UnconfirmedSaveException||e instanceof ClipboardStore.StaleClearException){
            String title=e instanceof ClipboardStore.StaleClearException?"历史未清空":"历史结果未确认";
            new AlertDialog.Builder(this).setTitle(title).setMessage(e.getMessage())
                .setPositiveButton("知道了",null).show();
        }else error();
    }
    private AlertDialog confirmationDialog;

    private void dismissConfirmation(){
        AlertDialog current=confirmationDialog;
        confirmationDialog=null;
        if(current!=null)current.dismiss();
    }

    private void showConfirmation(String title,String message,String action,Runnable confirmed){
        dismissConfirmation();
        AlertDialog next=new AlertDialog.Builder(this).setTitle(title).setMessage(message)
            .setNegativeButton("取消",(dialog,which)->{
                if(confirmationDialog==dialog)dismissConfirmation();
            }).setPositiveButton(action,(dialog,which)->{
                AlertDialog current=confirmationDialog;
                if(current==null||current!=dialog||!current.isShowing()||isFinishing()||isDestroyed())return;
                confirmationDialog=null;
                confirmed.run();
            }).create();
        confirmationDialog=next;
        next.setOnDismissListener(dialog->{
            if(confirmationDialog==dialog)confirmationDialog=null;
        });
        next.show();
    }

    @Override protected void onPause(){
        dismissConfirmation();
        super.onPause();
    }

    @Override protected void onDestroy(){
        dismissConfirmation();
        super.onDestroy();
    }

    private SharedPreferences retentionPreferences;
    private RadioGroup retentionOptions;

    private void addRetentionControls(LinearLayout panel,SharedPreferences preferences){
        retentionPreferences=preferences;
        TextView duration=new TextView(this);
        duration.setText("未置顶内容的保存期限");
        duration.setTextColor(getColor(R.color.ink));
        duration.setPadding(0,dp(20),0,dp(8));
        panel.addView(duration);

        retentionOptions=new RadioGroup(this);
        retentionOptions.setSaveFromParentEnabled(false);
        for(int days:new int[]{1,7,30}){
            RadioButton option=new RadioButton(this);
            option.setId(days);
            option.setText(days==1?"24 小时":days+" 天");
            option.setTextColor(getColor(R.color.ink));
            option.setMinHeight(dp(48));
            option.setOnClickListener(view->saveRetention(days));
            retentionOptions.addView(option);
        }
        panel.addView(retentionOptions);
        showConfirmedRetention();
    }
    private void showConfirmedRetention(){
        if(retentionOptions==null)return;
        int days;
        try{days=retentionPreferences.getInt("days",7);}
        catch(ClassCastException invalid){days=View.NO_ID;}
        retentionOptions.check(retentionOptions.findViewById(days)==null?View.NO_ID:days);
    }
    private void saveRetention(int days){
        boolean saved=retentionPreferences.edit().putInt("days",days).commit();
        // A click changes the radio immediately. Redisplay the confirmed value
        // even when the backing preference cannot publish this edit.
        showConfirmedRetention();
        if(!saved)error();
    }
    @Override protected void onResume(){
        super.onResume();
        showConfirmedRetention();
    }
    private void previewClear(){
        dismissConfirmation();
        try{
            ClipboardStore store=ClipboardStore.get(this);
            ClipboardStore.ClearPreview preview=store.previewClear();
            if(preview.count==0){
                Toast.makeText(this,"暂无剪贴板历史",Toast.LENGTH_SHORT).show();
                return;
            }
            showConfirmation("清空剪贴板历史？",
                "清空这 "+preview.count+" 条历史，包括置顶条目。系统当前剪贴板、常用语和词库均保留。",
                "确认清空",()->{
                    try{
                        store.confirmClear(preview);
                        Toast.makeText(this,"历史已清空",Toast.LENGTH_SHORT).show();
                    }catch(java.io.IOException failure){error(failure);}
                });
        }catch(java.io.IOException failure){error(failure);}
    }
    @Override public void onCreate(Bundle saved){super.onCreate(saved);android.content.SharedPreferences preferences=getSharedPreferences("clipboard",0);LinearLayout panel=new LinearLayout(this);panel.setOrientation(LinearLayout.VERTICAL);panel.setPadding(dp(20),dp(20),dp(20),dp(24));panel.setBackgroundColor(getColor(R.color.paper));ScrollView scroll=new ScrollView(this);scroll.addView(panel);if(Build.VERSION.SDK_INT>=30)scroll.setOnApplyWindowInsetsListener((v,insets)->{android.graphics.Insets bars=insets.getInsets(WindowInsets.Type.systemBars()|WindowInsets.Type.displayCutout());v.setPadding(bars.left,bars.top,bars.right,bars.bottom);return insets;});setContentView(scroll);
        TextView title=new TextView(this);title.setText("剪贴板历史");title.setTextSize(26);title.setTextColor(getColor(R.color.ink));panel.addView(title);
        TextView explanation=new TextView(this);explanation.setText("默认关闭。开启后只在键盘显示时记录纯文本，打开面板也会读取当前纯文本。不会读取图片、文件或链接指向的内容。\n\n跳过系统敏感标记、密码输入框和禁止个性化学习的输入框；无法保证辨认所有未标记的秘密。关闭记录会保留已有历史，仍可手动清空。");explanation.setTextColor(getColor(R.color.muted));explanation.setPadding(0,dp(12),0,dp(16));panel.addView(explanation);
        Switch enabled=new Switch(this);enabled.setText("记录剪贴板历史");enabled.setContentDescription("记录剪贴板历史");enabled.setMinHeight(dp(56));enabled.setTextColor(getColor(R.color.ink));enabled.setChecked(preferences.getBoolean("enabled",false));panel.addView(enabled);
        enabled.setOnClickListener(v->{
            if(enabled.isChecked()){
                enabled.setChecked(false);
                showConfirmation("开启本机剪贴板历史？",
                    "普通文本可能包含敏感信息。只在键盘显示时记录，最多100条；你可随时关闭、删除或清空。不会上传或包含在词库备份中。",
                    "开启",()->saveConsent(preferences,enabled,true));
            }else{
                dismissConfirmation();
                saveConsent(preferences,enabled,false);
            }
        });
        addRetentionControls(panel,preferences);
        TextView limits=new TextView(this);limits.setText(R.string.clipboard_retention_limits);limits.setTextColor(getColor(R.color.muted));limits.setPadding(0,dp(12),0,dp(16));panel.addView(limits);
        Button clear=new Button(this);clear.setText("清空全部历史（含置顶）");KeyboardSkin.key(this,clear,false);clear.setOnClickListener(v->previewClear());panel.addView(clear,new LinearLayout.LayoutParams(-1,dp(56)));
        Button back=new Button(this);back.setText("返回");KeyboardSkin.key(this,back,false);back.setOnClickListener(v->finish());panel.addView(back,new LinearLayout.LayoutParams(-1,dp(48)));ThemeBars.navigation(this,getWindow());
    }
}
