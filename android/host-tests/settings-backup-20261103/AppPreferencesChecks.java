package org.wangshu.ime;
import android.content.*;import java.io.*;import java.util.*;import java.util.concurrent.*;
public final class AppPreferencesChecks {
 static int assertions;static void require(boolean ok,String message){assertions++;if(!ok)throw new AssertionError(message);}
 static final class Memory implements SharedPreferences {
  final Map<String,Object> values=new HashMap<>();final Map<String,Object> disk;final List<OnSharedPreferenceChangeListener> listeners=new ArrayList<>();int commits,editors;boolean fail,failEdit,throwCommit,skipDisk,failGetAll;Runnable beforeRead,afterCommit;
  Memory(Map<String,Object> disk){this.disk=disk;values.putAll(disk);}
  public Map<String,?> getAll(){if(beforeRead!=null)beforeRead.run();if(failGetAll)throw new IllegalStateException("synthetic read failure");return new HashMap<>(values);}public String getString(String k,String d){Object x=values.get(k);return x==null?d:(String)x;}public int getInt(String k,int d){Object x=values.get(k);return x==null?d:(Integer)x;}public long getLong(String k,long d){Object x=values.get(k);return x==null?d:(Long)x;}public float getFloat(String k,float d){Object x=values.get(k);return x==null?d:(Float)x;}public boolean getBoolean(String k,boolean d){Object x=values.get(k);return x==null?d:(Boolean)x;}@SuppressWarnings("unchecked") public Set<String> getStringSet(String k,Set<String>d){Object x=values.get(k);return x==null?d:(Set<String>)x;}public boolean contains(String k){return values.containsKey(k);}public void registerOnSharedPreferenceChangeListener(OnSharedPreferenceChangeListener x){listeners.add(x);}public void unregisterOnSharedPreferenceChangeListener(OnSharedPreferenceChangeListener x){listeners.remove(x);}
  public Editor edit(){editors++;if(failEdit)throw new IllegalStateException("synthetic editor failure");return new Editor(){Map<String,Object> puts=new HashMap<>();boolean clear;public Editor putString(String k,String x){puts.put(k,x);return this;}public Editor putStringSet(String k,Set<String>x){puts.put(k,x==null?null:new HashSet<>(x));return this;}public Editor putInt(String k,int x){puts.put(k,x);return this;}public Editor putLong(String k,long x){puts.put(k,x);return this;}public Editor putFloat(String k,float x){puts.put(k,x);return this;}public Editor putBoolean(String k,boolean x){puts.put(k,x);return this;}public Editor remove(String k){puts.put(k,null);return this;}public Editor clear(){clear=true;return this;}public boolean commit(){commits++;if(clear)values.clear();for(Map.Entry<String,Object>e:puts.entrySet())if(e.getValue()==null)values.remove(e.getKey());else values.put(e.getKey(),e.getValue());boolean ok=!fail;if(ok&&!skipDisk){disk.clear();disk.putAll(values);}if(afterCommit!=null)afterCommit.run();if(throwCommit)throw new IllegalStateException("synthetic unconfirmed commit");for(String k:puts.keySet())for(OnSharedPreferenceChangeListener l:new ArrayList<>(listeners))l.onSharedPreferenceChanged(Memory.this,k);return ok;}public void apply(){commit();}};}
 }
 static final class Owner extends Context {
  static final Map<Map<String,Map<String,Object>>,File> DIRECTORIES=new IdentityHashMap<>();
  final Map<String,Map<String,Object>> disk;final Map<String,Memory> memory=new HashMap<>();final File directory;Owner(){this(new HashMap<>());}Owner(Map<String,Map<String,Object>> disk){this.disk=disk;try{File prior=DIRECTORIES.get(disk);directory=prior==null?java.nio.file.Files.createTempDirectory("wangshu-settings-owner-").toFile():prior;DIRECTORIES.put(disk,directory);}catch(IOException error){throw new UncheckedIOException(error);}}
  public File getFilesDir(){return directory;}public File getDataDir(){return directory;}
  public Memory getSharedPreferences(String name,int mode){return memory.computeIfAbsent(name,key->new Memory(disk.computeIfAbsent(key,k->new HashMap<>())));}
 }
 static Map<SettingsBackup.Key,Object> custom(Owner c)throws Exception{return SettingsBackup.decode(SettingsBackup.encode(key->{
  if(key.name.equals("candidateFontDelta"))return 3;
  if(key.name.equals("cursorPredictions"))return false;
  if(key.name.equals("phraseEnglish")||key.name.endsWith("Predictions"))return true;
  return key.fallback;
 }));}
 static void invalidLoadedSettings(boolean legacy,String key,Object invalid)throws Exception {
  Owner owner=new Owner();
  Memory unified=owner.getSharedPreferences(AppPreferences.FILE,0);
  Memory keyboard=legacy?owner.getSharedPreferences("keyboard",0):unified;
  Memory clipboard=legacy?owner.getSharedPreferences("clipboard",0):unified;
  Memory learning=legacy?owner.getSharedPreferences("candidate-learning",0):unified;
  if(!legacy)unified.edit().putBoolean(AppPreferences.MIGRATED,true).commit();
  keyboard.edit().putString(legacy?"future":"keyboard:future","kept").commit();
  clipboard.edit().putBoolean(legacy?"enabled":"clipboard:enabled",true).commit();
  learning.edit().putBoolean(legacy?"enabled":"candidate-learning:enabled",true).commit();
  String[] path=key.split(":");
  Memory damaged=legacy?owner.getSharedPreferences(path[0],0):unified;
  String field=legacy?path[1]:key;
  if(invalid instanceof Integer)damaged.edit().putInt(field,(Integer)invalid).commit();
  else damaged.edit().putString(field,(String)invalid).commit();
  Map<String,?> original=damaged.getAll();int editors=unified.editors;
  String label=(legacy?"legacy ":"unified ")+key;
  require(!AppPreferences.writable(owner),label+" invalid stored value pauses settings");
  require(AppPreferences.open(owner,"keyboard").getInt("cursorStepDp",16)==16,label+" safe default");
  for(String group:AppPreferences.CAPTURE_GROUPS)
   require(!AppPreferences.open(owner,group).getBoolean("enabled",true),label+" forces both permissions off");
  try{AppPreferences.snapshot(owner);throw new AssertionError(label+" exported");}catch(IOException expected){assertions++;}
  byte[] defaults=SettingsBackup.encode(k->k.fallback);
  AppPreferences.RecoveryPreview preview=AppPreferences.previewRecovery(owner,defaults);
  require(unified.editors==editors&&original.equals(damaged.getAll()),label+" no write before confirmation");
  File evidence=AppPreferences.recover(owner,preview);
  require(!AppPreferences.writable(owner)&&new File(evidence,"manifest.tsv").isFile(),label+" evidence and paused old view");
  Owner reopened=new Owner(owner.disk);
  require(Arrays.equals(defaults,AppPreferences.snapshot(reopened)),label+" valid repaired settings");
  for(String group:AppPreferences.CAPTURE_GROUPS)
   require(!AppPreferences.open(reopened,group).getBoolean("enabled",true),label+" repair keeps both permissions off");
  require(legacy?original.equals(damaged.getAll()):"kept".equals(AppPreferences.open(reopened,"keyboard").getString("future",null)),label+" preserves original legacy group or unknown field");
 }
 static void loadedSettingsChecks()throws Exception {
  for(boolean legacy:new boolean[]{false,true}){
   invalidLoadedSettings(legacy,"keyboard:cursorStepDp",0);
   invalidLoadedSettings(legacy,"keyboard:cursorStepDp","16");
   invalidLoadedSettings(legacy,"clipboard:days",2);
   invalidLoadedSettings(legacy,"clipboard:enabled","true");
   invalidLoadedSettings(legacy,"candidate-learning:enabled",1);
   invalidLoadedSettings(legacy,"keyboard:numberSymbols"," ");
   Owner valid=new Owner();
   Memory raw=valid.getSharedPreferences(legacy?"keyboard":AppPreferences.FILE,0);
   if(!legacy)raw.edit().putBoolean(AppPreferences.MIGRATED,true).commit();
   String prefix=legacy?"":"keyboard:";
   raw.edit().putInt(prefix+"cursorStepDp",48).putString(prefix+"numberSymbols","+\n=")
       .putStringSet(prefix+"unknown",Collections.singleton("unchanged")).commit();
   for(Owner opened:new Owner[]{valid,new Owner(valid.disk)}){
    SharedPreferences settings=AppPreferences.open(opened,"keyboard");
    require(AppPreferences.writable(opened)&&settings.getInt("cursorStepDp",16)==48&&"+\n=".equals(settings.getString("numberSymbols",null))
        &&Collections.singleton("unchanged").equals(settings.getStringSet("unknown",null)),"valid sparse settings and unknown fields survive opening");
    for(String group:AppPreferences.CAPTURE_GROUPS)
     require(!AppPreferences.open(opened,group).getBoolean("enabled",false),"missing consent defaults off");
   }
  }
 }
 static void migrationConsentChecks()throws Exception {
  for(String fault:new String[]{"off","on","stale","mismatch","interrupted","pending"}){
   Owner owner=new Owner();
   Memory target=owner.getSharedPreferences(AppPreferences.FILE,0);
   boolean enabled=fault.equals("on")||fault.equals("pending")||fault.equals("interrupted");
   for(String group:AppPreferences.CAPTURE_GROUPS){
    if(fault.equals("stale"))target.values.put(group+":enabled",true);
    else owner.getSharedPreferences(group,0).edit().putBoolean("enabled",enabled).commit();
   }
   if(fault.equals("mismatch"))target.afterCommit=()->{
    for(String group:AppPreferences.CAPTURE_GROUPS)target.values.put(group+":enabled",true);
    target.disk.putAll(target.values);
   };
   if(fault.equals("interrupted"))target.throwCommit=true;
   if(fault.equals("pending"))SettingsRecoveryFiles.beginCaptureChange(owner.getFilesDir(),"clipboard");
   for(int i=0;i<3;i++){
    Owner current=i==0?owner:new Owner(owner.disk);
    for(String group:AppPreferences.CAPTURE_GROUPS){
     boolean expected=fault.equals("on")||(fault.equals("pending")&&group.equals("candidate-learning"));
     require(AppPreferences.open(current,group).getBoolean("enabled",false)==expected,
          "migration consent "+fault+" "+group+" open "+i);
    }
   }
   if(fault.equals("stale"))require(target.commits==0,"no merge with cached settings");
  }
 }
 public static void main(String[] args)throws Exception{
  migrationConsentChecks();
  loadedSettingsChecks();
  Owner c=new Owner();Memory oldKeyboard=c.getSharedPreferences("keyboard",0),oldClipboard=c.getSharedPreferences("clipboard",0),oldLearning=c.getSharedPreferences("candidate-learning",0);
  oldKeyboard.edit().putInt("cursorStepDp",23).putString("customFutureKey","kept").commit();oldClipboard.edit().putBoolean("enabled",true).putInt("days",30).commit();oldLearning.edit().putBoolean("enabled",true).commit();
  Map<String,?> oldK=oldKeyboard.getAll(),oldC=oldClipboard.getAll();SharedPreferences keyboard=AppPreferences.open(c,"keyboard"),clipboard=AppPreferences.open(c,"clipboard");
  require(keyboard.getInt("cursorStepDp",16)==23,"legacy migrated");require(keyboard.getString("customFutureKey",null).equals("kept"),"unknown key retained");require(clipboard.getBoolean("enabled",false),"existing capture optin preserved");require(oldKeyboard.getAll().equals(oldK)&&oldClipboard.getAll().equals(oldC),"legacy files unchanged");
  require(AppPreferences.open(c,"candidate-learning").getBoolean("enabled",false),"learning optin retained");
  List<String> events=new ArrayList<>();SharedPreferences.OnSharedPreferenceChangeListener listener=(prefs,key)->events.add(key);keyboard.registerOnSharedPreferenceChangeListener(listener);keyboard.edit().putInt("candidateFontDelta",1).commit();clipboard.edit().putInt("days",7).commit();require(events.equals(Arrays.asList("candidateFontDelta")),"listener group keys and isolation");keyboard.unregisterOnSharedPreferenceChangeListener(listener);keyboard.edit().putInt("candidateFontDelta",2).commit();require(events.size()==1,"listener unregistered");
  byte[] before=AppPreferences.snapshot(c);Map<SettingsBackup.Key,Object> incoming=custom(c);Memory unified=c.getSharedPreferences(AppPreferences.FILE,0);int count=unified.commits;AppPreferences.restore(c,before,incoming);require(unified.commits==count+1,"all groups one commit");require(keyboard.getInt("candidateFontDelta",0)==3&&AppPreferences.open(c,"associations").getBoolean("phraseEnglish",false),"both groups restored");require(clipboard.getBoolean("enabled",false)&&AppPreferences.open(c,"candidate-learning").getBoolean("enabled",false),"capture/learning flags untouched by restore");require(keyboard.getString("customFutureKey",null).equals("kept"),"future key retained by restore");
  SharedPreferences associations=AppPreferences.open(c,"associations");
  require(associations.getBoolean("builtinPredictions",false),"local prediction restored");
  require(associations.getBoolean("numericPredictions",false),"numeric panel prediction restored");
  require(!associations.getBoolean("cursorPredictions",true),"disabled caret prediction restored");
  byte[] enabledBackup=AppPreferences.snapshot(c);
  require(associations.edit().putBoolean("builtinPredictions",false).putBoolean("numericPredictions",false).putBoolean("cursorPredictions",true).commit(),"changed prediction settings after export");
  AppPreferences.restore(c,AppPreferences.snapshot(c),SettingsBackup.decode(enabledBackup));
  require(Arrays.equals(enabledBackup,AppPreferences.snapshot(c)),"local prediction restored to the exported state");
  byte[] stale=AppPreferences.snapshot(c);keyboard.edit().putInt("cursorStepDp",24).commit();count=unified.commits;try{AppPreferences.restore(c,stale,incoming);throw new AssertionError("stale accepted");}catch(IOException expected){assertions++;}require(unified.commits==count,"stale restore no commit");
  byte[] raceBefore=AppPreferences.snapshot(c);Thread other=new Thread(()->keyboard.edit().putInt("cursorStepDp",25).commit());other.start();other.join();try{AppPreferences.restore(c,raceBefore,incoming);throw new AssertionError("race accepted");}catch(IOException expected){assertions++;}require(keyboard.getInt("cursorStepDp",0)==25,"concurrent completed edit retained");
  byte[] failureBefore=AppPreferences.snapshot(c);Map<String,Object> diskBefore=new HashMap<>(unified.disk);Map<SettingsBackup.Key,Object> failureIncoming=SettingsBackup.decode(SettingsBackup.encode(key->key.name.equals("candidateFontDelta")?-3:key.name.equals("phraseEnglish")?false:key.fallback));unified.fail=true;
  try{AppPreferences.restore(c,failureBefore,failureIncoming);throw new AssertionError("failure accepted");}catch(IOException expected){require(expected.getMessage().contains("未确认"),"uncertain outcome surfaced");}require(unified.disk.equals(diskBefore),"failed single transaction leaves old whole disk model");require(keyboard.getInt("candidateFontDelta",0)==3,"failed commit retains confirmed application view");
  Owner reopened=new Owner(c.disk);require(AppPreferences.open(reopened,"keyboard").getInt("candidateFontDelta",0)==3&&AppPreferences.open(reopened,"associations").getBoolean("phraseEnglish",false),"restart old whole snapshot no mixed groups");
  require(AppPreferences.open(reopened,"associations").getBoolean("builtinPredictions",false),"failed restore preserves previous prediction value in reopened storage model");
  require(AppPreferences.open(reopened,"associations").getBoolean("numericPredictions",false),"reopened storage model retains the restored numeric setting");
  require(!AppPreferences.open(reopened,"associations").getBoolean("cursorPredictions",true),"reopened storage model retains disabled caret prediction");
  unified.fail=false;require(!keyboard.edit().putString("afterFailure","synthetic").commit()&&unified.disk.equals(diskBefore),"later edit cannot persist the unconfirmed backing memory");
  SharedPreferences rkey=AppPreferences.open(reopened,"keyboard"),rclip=AppPreferences.open(reopened,"clipboard");rkey.edit().clear().putString("only","new").commit();require(rkey.getAll().size()==1&&rclip.getBoolean("enabled",false),"clear restricted to group");
  Set<String> set=new HashSet<>(Arrays.asList("a"));rkey.edit().putStringSet("set",set).commit();set.add("b");require(rkey.getStringSet("set",null).size()==1,"set write defensive");Set<String> got=rkey.getStringSet("set",null);got.add("c");require(rkey.getStringSet("set",null).size()==1,"set read defensive");
  Owner bad=new Owner();bad.getSharedPreferences("keyboard",0).edit().putInt("cursorStepDp",31).commit();bad.getSharedPreferences(AppPreferences.FILE,0).fail=true;SharedPreferences badKey=AppPreferences.open(bad,"keyboard");require(badKey.getInt("cursorStepDp",16)==16,"failed migration returns safe defaults");require(!badKey.edit().putInt("cursorStepDp",32).commit()&&bad.getSharedPreferences("keyboard",0).getInt("cursorStepDp",0)==31,"failed migration refuses modifications");try{AppPreferences.snapshot(bad);throw new AssertionError("bad migration backed up");}catch(IOException expected){assertions++;}
  Owner portableOwner=new Owner();
  AppPreferences.open(portableOwner,"keyboard").edit().putInt("cursorStepDp",24).commit();
  AppPreferences.open(portableOwner,"clipboard").edit().putBoolean("enabled",true).putInt("days",30).commit();
  AppPreferences.open(portableOwner,"candidate-learning").edit().putBoolean("enabled",true).commit();
  byte[] portableBefore=AppPreferences.snapshot(portableOwner);
  byte[] portableFile=SettingsBackup.encodePortable(SettingsBackup.encode(k->
      k.name.equals("voiceOutputMode")?2:k.name.endsWith("Predictions")?true:k.fallback));
  var portableMerged=SettingsBackup.mergePortable(portableFile,portableBefore);
  require(Arrays.equals(portableBefore,AppPreferences.snapshot(portableOwner)),"portable preview is read-only");
  AppPreferences.restore(portableOwner,portableBefore,portableMerged);
  Owner portableReopened=new Owner(portableOwner.disk);
  require(AppPreferences.open(portableReopened,"keyboard").getInt("voiceOutputMode",0)==2&&
      AppPreferences.open(portableReopened,"associations").getBoolean("builtinPredictions",false)&&
      AppPreferences.open(portableReopened,"associations").getBoolean("numericPredictions",false),"portable values survive reopening synthetic store");
  require(AppPreferences.open(portableReopened,"keyboard").getInt("cursorStepDp",0)==24&&
      AppPreferences.open(portableReopened,"clipboard").getBoolean("enabled",false)&&
      AppPreferences.open(portableReopened,"clipboard").getInt("days",0)==30&&
      AppPreferences.open(portableReopened,"candidate-learning").getBoolean("enabled",false),"portable save protects local settings and consent");
  require(AppPreferences.managed("keyboard")&&!AppPreferences.managed("unknown-platform-setting"),"framework groups not intercepted");
  Owner reuseOwner=new Owner();SharedPreferences reuse=AppPreferences.open(reuseOwner,"keyboard");
  SharedPreferences.Editor putOnce=reuse.edit().putInt("i",1);putOnce.commit();reuse.edit().putInt("i",2).commit();putOnce.commit();require(reuse.getInt("i",0)==2,"reused editor does not replay committed put");
  SharedPreferences.Editor removeOnce=reuse.edit().remove("i");removeOnce.commit();reuse.edit().putInt("i",3).commit();removeOnce.commit();require(reuse.getInt("i",0)==3,"reused editor does not replay committed remove");
  SharedPreferences.Editor clearOnce=reuse.edit().clear();clearOnce.commit();reuse.edit().putInt("i",4).commit();clearOnce.commit();require(reuse.getInt("i",0)==4,"reused editor does not replay committed group clear");
  SharedPreferences.Editor applyOnce=reuse.edit().putInt("i",5);applyOnce.apply();reuse.edit().putInt("i",6).apply();applyOnce.apply();require(reuse.getInt("i",0)==6,"reused editor does not replay applied put");
  Memory reuseFile=reuseOwner.getSharedPreferences(AppPreferences.FILE,0);reuseFile.fail=true;SharedPreferences.Editor failedOnce=reuse.edit().putInt("i",7);require(!failedOnce.commit(),"failed reused editor first commit remains false");reuseFile.fail=false;int attempts=reuseFile.commits;require(!reuse.edit().putInt("i",8).commit()&&!failedOnce.commit()&&reuseFile.commits==attempts&&reuse.getInt("i",0)==6,"failed commit pauses writes and retains the confirmed result");
  Owner damaged=new Owner();damaged.getSharedPreferences("clipboard",0).edit().putBoolean("enabled",true).commit();damaged.getSharedPreferences("candidate-learning",0).edit().putBoolean("enabled",true).commit();
  SharedPreferences dclip=AppPreferences.open(damaged,"clipboard"),dlearn=AppPreferences.open(damaged,"candidate-learning");dclip.edit().putBoolean("enabled",false).commit();dlearn.edit().putBoolean("enabled",false).commit();require(!dclip.getBoolean("enabled",true)&&!dlearn.getBoolean("enabled",true),"capture consent disabled before damage");
  damaged.disk.get(AppPreferences.FILE).clear();Owner missing=new Owner(damaged.disk);require(!AppPreferences.open(missing,"clipboard").getBoolean("enabled",false)&&!AppPreferences.open(missing,"candidate-learning").getBoolean("enabled",false),"missing unified file never reimports retained legacy consent");require(!AppPreferences.open(missing,"clipboard").edit().putBoolean("enabled",true).commit(),"missing unified marker blocks writes");try{AppPreferences.snapshot(missing);throw new AssertionError("damaged store backed up");}catch(IOException expected){assertions++;}
  Owner corrupt=new Owner();corrupt.getSharedPreferences("clipboard",0).edit().putBoolean("enabled",true).commit();File xmlFolder=new File(corrupt.getDataDir(),"shared_prefs");require(xmlFolder.mkdir(),"synthetic XML folder created");java.nio.file.Files.writeString(new File(xmlFolder,AppPreferences.FILE+".xml").toPath(),"synthetic-corrupt-XML");require(!AppPreferences.open(corrupt,"clipboard").getBoolean("enabled",false),"existing unparsed XML without marker fails closed");
  Owner interrupted=new Owner();interrupted.getSharedPreferences("clipboard",0).edit().putBoolean("enabled",true).commit();java.nio.file.Files.writeString(new File(interrupted.getFilesDir(),AppPreferences.FILE+".migration-attempted").toPath(),"synthetic interrupted attempt");require(!AppPreferences.open(interrupted,"clipboard").getBoolean("enabled",false),"interrupted first migration never reimports legacy consent");
  System.out.println("PASS AppPreferences: "+assertions+" assertions; actual adapter, "+(System.getProperty("wangshu.hostTest.directorySync")==null?"production directory sync":"SYNTHETIC directory-sync acknowledgements")+"; synthetic SharedPreferences/context/disk model; Android atomic-file/runtime NOT_RUN");
 }
}
