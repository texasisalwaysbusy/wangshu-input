#!/usr/bin/env python3
"""Actual editing classes + extracted service lifecycle, synthetic Android only."""
import ast, hashlib, json, re, subprocess, sys
from pathlib import Path
# Each independent entry has a fixed denominator and distinct receipt.
groups={
    'mixed-digits': ('mixedDigits',34,'MixedDigits'),
    'delete-signals': ('deleteSignals',346,'DeleteSignals'),
    'editable-draft': ('draft',44,None),
    'draft-ownership': ('ownership',52,'DraftOwnership'),
    'slide-receipts': ('slideReceipts',7,'SlideReceipts'),
    'key-delete': ('keyDelete',48,'KeyDelete'),
    'panel-keys': ('panelKeys',60,'PanelKeys'),
    'drag-keys': ('dragKeys',32,'DragKeys'),
    'drag-touch': ('dragTouch',24,'DragTouch'),
    'bulk-recovery': ('bulk',60,'BulkRecovery'),
    'prefix-follow': ('prefix',44,'PrefixFollow'),
    'prefix-rebind': ('rebind',56,'PrefixRebind'),
    'prefix-move': ('move',46,'PrefixMove'),
    'prefix-notice': ('notice',6,'PrefixNotice'),
    'preedit-visit': ('visit',24,'PreeditVisit'),
    'preedit-events': ('event',72,'PreeditEvents'),
    'preedit-boundary': ('boundary',32,'PreeditBoundary'),
    'preedit-repeat': ('repeat',64,'PreeditRepeat'),
    'preedit-first': ('first',168,'PreeditFirst'),
    'preedit-release': ('release',72,'PreeditRelease'),
    'preedit-routing': ('routing',64,'PreeditRouting'),
    'visibility': ('visible',690,'OpeningVisibility'),
    'opening-signals': ('openingSignals',720,'OpeningSignals'),
}
mode_args=sys.argv[3:]
opaque=mode_args[-1:]==['--require-opaque-delete']
if opaque:
    mode_args=mode_args[:-1]
    if mode_args not in ([],['--require-position'],['--require-position','--require-editable-draft']):
        raise SystemExit('Use --require-opaque-delete with a whole-suite mode only')
selected=next((label for label in groups if mode_args==['--require-'+label]),None)
if len(sys.argv)<3 or (not selected and mode_args not in ([],['--require-position'],
                                                          ['--require-position','--require-editable-draft'])):
    raise SystemExit('usage: run.py PROJECT NEW_OUTPUT_DIRECTORY ([--require-position] [--require-editable-draft] [--require-opaque-delete] | '
                     +' | '.join('--require-'+label for label in groups)+')')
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
space_guards=list(re.finditer(r'if\s*\(\s*text\.equals\("空格"\)\s*\)',button[start:]))
if len(space_guards)!=1:raise RuntimeError('Expected exactly one space-button guard')
listener=button[start:start+space_guards[0].start()].strip()
assert listener.endswith(');')
sigs += [key for key in ['private static boolean passwordType(', 'private void protectInputType(', 'private int refreshInputProtection('] if key in service]
sigs += ['@Override public boolean onKeyDown(', '@Override public boolean onKeyUp(', 'private static boolean isHardwareEnter(']
sigs += [key for key in ['private void resetFocusedInput(', 'private boolean adoptPasswordSurface('] if key in service]
sigs += ['public boolean insert(Object candidate,', 'private static final class SplitOwner ',
         'public Object bindClipboard(', 'public Object bindPhrase(', 'public Object splitOwner()', 'public boolean splitCurrent(', 'private boolean splitFieldCurrent(',
         'public SplitSelection.Snapshot snapshotSplit(', 'private boolean ownedTokenSelected(', 'public boolean replaceSplit(']
sigs += ['private Button symbolButton(', 'private void chooseSymbol(', 'private boolean writeDisplayedAction(']
sigs.append('private void requestOpeningPosition(')
sigs.append('private void undoBeforeCaret(')
sigs.append('private static boolean voiceComposingSpan(')
sigs += ['private final class CursorWatch ', 'private boolean observeTypingAnchor(']
# Exercise the actual 123 branch. Old sources serve as the negative control.
bottom=take(service,'private void bottom(')
if 'add(r,"123",1,this::openNumberKeys)' in bottom:
    assert 'else if(mixedDigitsCurrent())mixedDigitKeys();' in take(service,'private void rebuild(')
    assert 'if(leaveMixedDigitsIfNeeded())return;' in take(service,'private void refresh(')
    digits='private EntryField mixedDigitField;\n'+'\n'.join(take(service,key) for key in (
        'private void openNumberKeys(', 'private boolean mixedDigitsCurrent(',
        'private boolean leaveMixedDigitsIfNeeded(', 'private void mixedDigitKeys('))
else:
    legacy=re.search(r'add\(r,"123",1,\(\)->(\{[^{}]*\})\);',bottom)
    if not legacy:raise ValueError('Cannot identify soft digit action')
    digits='private void openNumberKeys()'+legacy.group(1)+"""
        private boolean mixedDigitsCurrent(){return false;}
        private boolean leaveMixedDigitsIfNeeded(){return false;}
        private void mixedDigitKeys(){}
    """
fragments={sig:take(service,sig) for sig in sigs}
# Use the real listener of the dispatch button, not a test-side edit switch.
# The backspace button replaces this listener and is covered by key-delete.
editor=take(service,'private void editorKeys(')
marker='Button b=button(label,'
if editor.count(marker)!=1:raise ValueError('Unexpected editor panel binding')
action=take(editor,marker+'()->').removeprefix(marker)
fragments['private void editorResult(']=take(service,'private void editorResult(')
fragments['captured editing panel listener']=(
    'Runnable captureEditorKey(String label){\nRunnable action='+action+';\n'
    'Button b=new Button();\n'+listener+'\nreturn ()->b.callback.run(b);\n}')
# Exclude only the icon layout; use the service's actual click, hold timer,
# drag, cancellation and release code through the end of cursorButton().
cursor=take(service,'private ImageButton cursorButton(')
binding='KeyTarget target = new KeyTarget();'
if cursor.count(binding)!=1 or cursor.count('b.setOnTouchListener(')!=1:
    raise ValueError('Unexpected cursor listener binding')
fragments['captured cursor listeners']=(
    'DragButton captureCursor(){\nDragButton b=new DragButton();\n'+cursor[cursor.index(binding):])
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
 public static final int META_SHIFT_ON=1,META_ALT_ON=2,META_CTRL_ON=4096,ACTION_DOWN=0,ACTION_UP=1;
 public static final int KEYCODE_ESCAPE=111,KEYCODE_DEL=67,KEYCODE_FORWARD_DEL=112,KEYCODE_ENTER=66,KEYCODE_NUMPAD_ENTER=160,
   KEYCODE_SPACE=62,KEYCODE_PAGE_UP=92,KEYCODE_PAGE_DOWN=93,KEYCODE_DPAD_UP=19,KEYCODE_DPAD_DOWN=20;
 public final int action;
 final int unicode;
 int key;
 public int getKeyCode(){return key;}
 public boolean isPrintingKey(){return unicode>=32&&unicode<127||key>=29&&key<=54||key>=7&&key<=16;}
 int device=1,repeats,modifiers;long down;
 public KeyEvent(long d,long e,int a,int c,int r,int m){action=a;unicode=0;key=c;}
 public KeyEvent(long d,long e,int a,int c,int r,int m,int id,int scan){
    this(d,e,a,c,r,m);device=id;down=d;repeats=r;modifiers=m;
 }
 public KeyEvent(int unicode){this.action=ACTION_DOWN;this.unicode=unicode;}
 public KeyEvent(int unicode,long time,int id,int count,int mods){this(unicode);down=time;device=id;repeats=count;modifiers=mods;}
 public int getDeviceId(){return device;}public long getDownTime(){return down;}
 public int getRepeatCount(){return repeats;}public int getUnicodeChar(){return unicode;}
 public boolean isAltPressed(){return (modifiers&META_ALT_ON)!=0;}
 public boolean isCtrlPressed(){return (modifiers&META_CTRL_ON)!=0;}
 public boolean isShiftPressed(){return (modifiers&META_SHIFT_ON)!=0;}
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
stubs['org/wangshu/ime/WangshuIme.java']=(here/'Service.java.in').read_text().replace('SURFACE_GUARD',surface_guard).replace('PANEL_SELECTION',panel_selection).replace('EMOJI_ADAPTER',emoji).replace('PRESS_LISTENER',listener).replace('DIGIT_METHODS',digits).replace('PRODUCTION_METHODS','\n'.join(fragments.values()))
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
# Compile the real outer touch surface for the independent DraftOwnership entry.
# Read only the literal platform doubles. Never execute the other test runner.
touch_source=(here.parent/'voice-ui-20261104/run_touch.py').read_bytes()
touch_ast=ast.parse(touch_source)
touch_stubs=ast.literal_eval(next(n.value for n in touch_ast.body if isinstance(n,ast.Assign)
                                  and isinstance(n.targets[0],ast.Name) and n.targets[0].id=='stubs'))
if set(touch_stubs)!=set(['android/content/Context.java','android/graphics/Rect.java',
                          'android/view/ViewParent.java','android/view/View.java',
                          'android/view/MotionEvent.java','android/widget/FrameLayout.java',
                          'org/wangshu/ime/VoiceHoldOverlay.java']) or stubs.keys() & touch_stubs.keys():
    raise ValueError('Unexpected touch fixture contents or duplicate Android stub')
stubs.update(touch_stubs)
view='android/view/View.java'
stubs[view]=stubs[view].replace('public class View {',
    'public class View { public interface OnTouchListener { boolean onTouch(View v, MotionEvent e); }')
files=[src/'VoiceEditChannel.java',src/'VoiceHoldTouchSurface.java',src/'VoiceHoldController.java']
for name,text in stubs.items():
 p=out/'stubs'/name;p.parent.mkdir(parents=True,exist_ok=True);p.write_text(text);files.append(p)
files += [src/name for name in ['EditorActions.java','BeforeCaretEditor.java','BackspaceGesture.java','MixedComposition.java','SplitSelection.java','EmojiSelection.java','PendingTextCommit.java','EnterPolicy.java','EnterSequenceTracker.java','FuzzyPinyin.java','PreeditSelection.java','VoiceCommitUndo.java']]
boundary_source=here.parent/'editor-boundary-20261103/GraphemeSource.java'
files += [here/'ChromeChecks.java',src/'GraphemeMap.java',boundary_source]
receipt={'panel_sha256':hashlib.sha256(panel_source.encode()).hexdigest(),'scope':'Production classes and verbatim extracted service methods, simulated callbacks and snapshots. Java regex \\X models the native Unicode boundary index. Android APK/UI/Binder/Chrome/device NOT_RUN. Device failure is not independently reproduced.','source_sha256':{str(p.relative_to(src)):hashlib.sha256(p.read_bytes()).hexdigest() for p in files if p.is_relative_to(src)},'service_sha256':hashlib.sha256(service.encode()).hexdigest(),'emoji_sha256':hashlib.sha256(emoji.encode()).hexdigest(),'listener_sha256':hashlib.sha256(listener.encode()).hexdigest(),'method_sha256':{k:hashlib.sha256(v.encode()).hexdigest() for k,v in fragments.items()},'test_sha256':{p.name:hashlib.sha256(p.read_bytes()).hexdigest() for p in here.iterdir() if p.is_file()},'commands':[],'success':False}
receipt['boundary_source_sha256']=hashlib.sha256(boundary_source.read_bytes()).hexdigest()
receipt['positionMode']=groups[selected][0]+'-only' if selected else 'require-position' if mode_args else 'legacy'
receipt['touchStubSourceSha256']=hashlib.sha256(touch_source).hexdigest()
receipt['editableDraft']='--require-editable-draft' in mode_args
receipt['opaqueDelete']=opaque
receipt['digit_source_sha256']=hashlib.sha256(digits.encode()).hexdigest()
for field,_,_ in groups.values():receipt[field+'Cases']=[]
receipt['positionCases']=[]
entry=groups[selected][2] if selected else None
main=['org.wangshu.ime.ChromeChecks$'+entry] if entry else ['org.wangshu.ime.ChromeChecks',*mode_args,*(['--require-opaque-delete'] if opaque else [])]
for label,cmd in [('compile',['java','-m','jdk.compiler/com.sun.tools.javac.Main','-encoding','UTF-8','-d',out/'classes',*files]),('run',['java','-cp',out/'classes',*main])]:
 result=subprocess.run(list(map(str,cmd)),capture_output=True,text=True);(out/(label+'.txt')).write_text(result.stdout+result.stderr);print(result.stdout+result.stderr,end='');receipt['commands'].append({'label':label,'command':list(map(str,cmd)),'returncode':result.returncode})
 if label=='run':
  for row in result.stdout.splitlines():
   if row.startswith(('PASS ','FAIL ')):
    label=row.split(' ',2)[1]
    if label in groups:receipt[groups[label][0]+'Cases'].append(row)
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
positions_ok=not cases if selected else receipt['positionCasesComplete'] and all(x['result']=='PASS' for x in cases)
coverage_ok=True
for label,(field,count,_) in groups.items():
    rows=receipt[field+'Cases']
    complete=len(rows)==count and len({row.split()[2] for row in rows})==count
    receipt[field+'CasesComplete']=complete
    if '--require-'+label in mode_args:
        coverage_ok &= complete and all(row.startswith('PASS ') for row in rows)
    else:
        coverage_ok &= not rows
receipt['success']=positions_ok and coverage_ok and len(receipt['commands'])==2 and all(x['returncode']==0 for x in receipt['commands'])
(out/'RESULT.json').write_text(json.dumps(receipt,indent=2)+'\n')
sys.exit(0 if receipt['success'] else 1)
