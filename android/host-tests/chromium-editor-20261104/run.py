#!/usr/bin/env python3
"""Actual editing classes + extracted service lifecycle, synthetic Android only."""
import ast, hashlib, json, subprocess, sys
from pathlib import Path
if len(sys.argv) not in (3,4) or sys.argv[3:] not in ([],['--require-position']):
    raise SystemExit('usage: run.py PROJECT NEW_OUTPUT_DIRECTORY [--require-position]')
mode_args=sys.argv[3:]
root,out=map(lambda x:Path(x).resolve(),sys.argv[1:3]);out.mkdir(parents=True,exist_ok=False)
here=Path(__file__).resolve().parent;src=root/'android/app/src/main/java/org/wangshu/ime'
helper=(here.parent/'mixed-integration-20261103/run_render_checks.py').read_text();ns={};exec(helper[helper.index('def take('):helper.index('fragments=')],ns);take=ns['take']
service=(src/'WangshuIme.java').read_text()
sigs=['public boolean privateInput()', 'int editorSession()', 'private void createBackspace()', 'private void cancelBackspace()', 'private BackspaceGesture.DeleteResult backspaceStep(', 'private void updateEntryComposition(', 'private static final class TextWrite', 'private boolean textWriteFields(', 'private boolean textWriteCurrent(', '@Override public void onStartInput(', '@Override public void onFinishInput()', '@Override public void onWindowHidden()', '@Override public void onUpdateSelection(', 'private SplitSelection.Snapshot snapshotFrom(', 'private void discardPreedit()', 'private boolean reconcilePreeditSelection()', 'private boolean insertEditorText(', 'static boolean sameVoiceSnapshot(']
sigs += ['private void key(String key)', 'private void space()', 'private void punctuation(char c)', 'private void enter(boolean forceNewline)', 'private boolean candidatesReady()', 'private boolean chooseEntry(', 'private boolean finishEntry(', 'private void commitEntry(', 'private boolean prepareTextWrite(', 'private void retireAcceptedEntry(', 'private static final class EntryField', 'private void bindEntrySuffix(', 'private PendingTextCommit.Result writeBound(', 'private boolean commitText(', 'private boolean commit(', 'private boolean commitPending(', 'private boolean finishRaw()', 'private boolean commitCandidate(', 'private boolean choose(int index)', 'private boolean candidateContinuationCurrent(', 'static boolean verifiedCandidateInsertion(', 'private static final class CandidateClick', 'private boolean candidateClickFields(', 'private boolean candidateClickCurrent(', 'private boolean candidateAfterCommitCurrent(']
sigs += ['private void startLocalCommand()',
         'static SplitSelection.Snapshot connectionSnapshot(InputConnection editor){',
         'private static SplitSelection.Snapshot connectionSnapshot(',
         'private boolean pendingTargetMatches(', 'private SplitSelection.Snapshot writableSnapshot(',
         'private boolean hostReportsComposing()']
sigs += ['private void backspace()', 'BooleanSupplier editorFieldGuard()']
sigs += [
    '@Override public void onFinishInputView(',
    '@Override public void onFinishCandidatesView(',
    '@Override public void onViewClicked(',
    '@Override public void onWindowShown()',
    '@Override public void onStartInputView(',
    '@Override public void onBindInput(',
    '@Override public void onUnbindInput(',
    'private void bindPosition(',
    'private void restorePositionBinding(',
    'private void rebindInputSurface(',
    'private void retireInputTarget('
]
sigs += [key for key in ['private final class KeyTarget','private Runnable boundKeyAction('] if key in service]
button=take(service,'private Button button(')
start=button.index('b.setOnClickListener(')
if 'Runnable click = boundKeyAction(action);' in button:start=button.index('Runnable click = boundKeyAction(action);')
listener=button[start:button.index('if(text.equals("空格"))',start)].strip()
assert listener.endswith(');')
sigs += [key for key in ['private static boolean passwordType(', 'private void protectInputType(', 'private int refreshInputProtection('] if key in service]
sigs += ['@Override public boolean onKeyDown(', 'private static boolean isHardwareEnter(']
sigs += [key for key in ['private void resetFocusedInput(', 'private boolean adoptPasswordSurface('] if key in service]
sigs += ['public boolean insert(Object candidate,', 'private static final class SplitOwner ',
         'public Object bindClipboard(', 'public Object bindPhrase(', 'public Object splitOwner()', 'public boolean splitCurrent(', 'private boolean splitFieldCurrent(',
         'public SplitSelection.Snapshot snapshotSplit(', 'private boolean ownedTokenSelected(', 'public boolean replaceSplit(']
sigs += ['private Button symbolButton(', 'private void chooseSymbol(', 'private boolean writeDisplayedAction(']
sigs.append('private void requestOpeningPosition(')
sigs.append('private void undoBeforeCaret(')
sigs.append('private static boolean voiceComposingSpan(')
sigs += ['private final class CursorWatch ', 'private boolean observeTypingAnchor(']
fragments={sig:take(service,sig) for sig in sigs}
# Compile the actual EmojiSelection adapter with simulated UI and favorites.
math=take(service,'private void mathKeys()')
begin=math.index('EmojiSelection.Host guard=')
finish=math.index('EmojiSelection.Token token=EmojiSelection.capture(guard);',begin)
binding=math[math.index('final int session=inputSession;'):math.index('EmojiCatalog.Kind kind=')]
fragments['captured emoji adapter']=binding+math[begin:finish]+'EmojiSelection.Token token=EmojiSelection.capture(guard);'
emoji=fragments.pop('captured emoji adapter')


# Reuse explicit Android stubs, never production replacements for the editing classes.
tree=ast.parse((here.parent/'editor-boundary-20261103/run.py').read_text());stubs=ast.literal_eval(next(n.value for n in tree.body if isinstance(n,ast.Assign) and any(isinstance(t,ast.Name) and t.id=='stubs' for t in n.targets)))
stubs['android/view/inputmethod/InputConnection.java']=stubs['android/view/inputmethod/InputConnection.java'].replace('int GET_TEXT_WITH_STYLES=1;', 'int GET_TEXT_WITH_STYLES=1,CURSOR_UPDATE_IMMEDIATE=1,CURSOR_UPDATE_MONITOR=2,CURSOR_UPDATE_FILTER_INSERTION_MARKER=16;default boolean requestCursorUpdates(int mode,int filter){return false;}default boolean setComposingText(CharSequence s,int p){return false;}default boolean performEditorAction(int a){return false;}')
stubs['android/view/inputmethod/EditorInfo.java']='package android.view.inputmethod;public class EditorInfo {public String fieldName,packageName;public int actionId,fieldId,inputType=1,imeOptions,initialSelStart=-1,initialSelEnd=-1;public static final int IME_FLAG_NO_PERSONALIZED_LEARNING=0x1000000,IME_MASK_ACTION=255,IME_ACTION_GO=2,IME_ACTION_SEARCH=3,IME_ACTION_SEND=4,IME_ACTION_NEXT=5,IME_ACTION_DONE=6,IME_ACTION_PREVIOUS=7,IME_FLAG_NO_ENTER_ACTION=1073741824;}'
stubs['android/text/InputType.java']='package android.text;public class InputType {public static final int TYPE_TEXT_FLAG_MULTI_LINE=131072,TYPE_MASK_CLASS=15,TYPE_MASK_VARIATION=4080,TYPE_CLASS_TEXT=1,TYPE_CLASS_NUMBER=2,TYPE_CLASS_PHONE=3,TYPE_TEXT_VARIATION_PASSWORD=128,TYPE_TEXT_VARIATION_VISIBLE_PASSWORD=144,TYPE_TEXT_VARIATION_WEB_PASSWORD=224,TYPE_NUMBER_VARIATION_PASSWORD=16;}'
stubs['android/view/ViewConfiguration.java']='package android.view;public class ViewConfiguration {public static int getLongPressTimeout(){return 500;}public static ViewConfiguration get(Object o){return new ViewConfiguration();}public int getScaledTouchSlop(){return 8;}}'
stubs['android/view/KeyEvent.java']='''package android.view;
public final class KeyEvent {
 public static final int META_SHIFT_ON=1,ACTION_DOWN=0,ACTION_UP=1;
 public static final int KEYCODE_ESCAPE=111,KEYCODE_DEL=67,KEYCODE_ENTER=66,KEYCODE_NUMPAD_ENTER=160,
   KEYCODE_SPACE=62,KEYCODE_PAGE_UP=92,KEYCODE_PAGE_DOWN=93;
 public final int action;
 final int unicode;
 public KeyEvent(long d,long e,int a,int c,int r,int m){action=a;unicode=0;}
 public KeyEvent(int unicode){this.action=ACTION_DOWN;this.unicode=unicode;}
 public int getDeviceId(){return 1;}public long getDownTime(){return 0;}
 public int getRepeatCount(){return 0;}public int getUnicodeChar(){return unicode;}
 public boolean isAltPressed(){return false;}public boolean isCtrlPressed(){return false;}
 public boolean isShiftPressed(){return false;}
}'''
panel_source=(src/'PersonalPanel.java').read_text()
assert 'b.setOnClickListener(v->dispatch(generation, click));' in panel_source
panel_selection='long viewGeneration;private boolean dispatching;private long dispatchGeneration;'
panel_selection+=take(panel_source,'boolean actionCurrent()')
panel_selection+=take(panel_source,'private void dispatch(').removeprefix('private ')
panel_selection+=take(panel_source,'boolean splitSelectionChanged()')
rebuild=take(service,'private void rebuild()')
surface_guard='if (isInputViewShown() && adoptPasswordSurface()) return;'
if 'adoptPasswordSurface(' in service:
 assert surface_guard in rebuild
else:surface_guard=''
stubs['org/wangshu/ime/WangshuIme.java']=(here/'Service.java.in').read_text().replace('SURFACE_GUARD',surface_guard).replace('PANEL_SELECTION',panel_selection).replace('EMOJI_ADAPTER',emoji).replace('PRESS_LISTENER',listener).replace('PRODUCTION_METHODS','\n'.join(fragments.values()))
# Use the production same-thread revision channel, with only Android framework types stubbed.
stubs['android/os/Bundle.java']="""package android.os;
public final class Bundle {
    private final java.util.HashMap<String,Object> entries=new java.util.HashMap<>();
    public Bundle(){}
    public Bundle(Bundle other){entries.putAll(other.entries);}
    public void putString(String key,String s){entries.put(key,s);}
    public void putLong(String key,long n){entries.put(key,n);}
    public String getString(String key){return (String)entries.get(key);}
    public long getLong(String key,long fallback){return (Long)entries.getOrDefault(key,fallback);}
}"""
stubs['android/os/SystemClock.java']="""package android.os;
public final class SystemClock {
    public static long uptimeMillis(){return 1;}
    public static long elapsedRealtime(){return 1;}
    public static long elapsedRealtimeNanos(){return 1000000;}
}"""
meta='android/view/inputmethod/EditorInfo.java'
stubs[meta]=stubs[meta].replace('class EditorInfo {','class EditorInfo {public android.os.Bundle extras;')
api='android/view/inputmethod/InputConnection.java'
stubs[api]=stubs[api].replace('interface InputConnection {',
    'interface InputConnection {default boolean performPrivateCommand(String action, android.os.Bundle args){return false;}')
files=[src/'VoiceEditChannel.java']
for name,text in stubs.items():
 p=out/'stubs'/name;p.parent.mkdir(parents=True,exist_ok=True);p.write_text(text);files.append(p)
files += [src/name for name in ['EditorActions.java','BeforeCaretEditor.java','BackspaceGesture.java','MixedComposition.java','SplitSelection.java','EmojiSelection.java','PendingTextCommit.java','EnterPolicy.java','EnterSequenceTracker.java','FuzzyPinyin.java','PreeditSelection.java','VoiceCommitUndo.java']]
files += [here/'ChromeChecks.java']
receipt={'panel_sha256':hashlib.sha256(panel_source.encode()).hexdigest(),'scope':'Production classes and verbatim extracted service methods, simulated callbacks and snapshots. Java regex \\X replaces Android ICU. Android APK/UI/Binder/Chrome/device NOT_RUN. Device failure is not independently reproduced.','source_sha256':{str(p.relative_to(src)):hashlib.sha256(p.read_bytes()).hexdigest() for p in files if p.is_relative_to(src)},'service_sha256':hashlib.sha256(service.encode()).hexdigest(),'emoji_sha256':hashlib.sha256(emoji.encode()).hexdigest(),'listener_sha256':hashlib.sha256(listener.encode()).hexdigest(),'method_sha256':{k:hashlib.sha256(v.encode()).hexdigest() for k,v in fragments.items()},'test_sha256':{p.name:hashlib.sha256(p.read_bytes()).hexdigest() for p in here.iterdir() if p.is_file()},'commands':[],'success':False}
receipt['positionMode']='require-position' if mode_args else 'legacy'
receipt['positionCases']=[]
for label,cmd in [('compile',['java','-m','jdk.compiler/com.sun.tools.javac.Main','-encoding','UTF-8','-d',out/'classes',*files]),('run',['java','-cp',out/'classes','org.wangshu.ime.ChromeChecks',*mode_args])]:
 result=subprocess.run(list(map(str,cmd)),capture_output=True,text=True);(out/(label+'.txt')).write_text(result.stdout+result.stderr);print(result.stdout+result.stderr,end='');receipt['commands'].append({'label':label,'command':list(map(str,cmd)),'returncode':result.returncode})
 if label=='run':
  for row in result.stdout.splitlines():
   if not row.startswith('OBS_BOUND '):continue
   fields=dict(chunk.split('=',1) for chunk in row.split()[1:])
   receipt['positionCases'].append({key:(int(val) if val.isdecimal() else
       val=='true' if val in ('true','false') else val) for key,val in fields.items()})
 if result.returncode:break
expected={(kind,signal) for kind in ('direct','candidate','raw','symbol','emoji','favorite','enter')
          for signal in ('none','next')}
cases=receipt['positionCases']
receipt['positionCasesComplete']=(len(cases)==len(expected) and
    {(item['kind'],item['signal']) for item in cases}==expected and
    all(item['mode']==receipt['positionMode'] and item['api']==26 for item in cases))
receipt['success']=receipt['positionCasesComplete'] and all(x['result']=='PASS' for x in cases) and len(receipt['commands'])==2 and all(x['returncode']==0 for x in receipt['commands']);(out/'RESULT.json').write_text(json.dumps(receipt,indent=2)+'\n');sys.exit(0 if receipt['success'] else 1)
