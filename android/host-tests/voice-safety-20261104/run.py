#!/usr/bin/env python3
"""Bind synthetic voice/toolbar checks to production method bodies. No device, microphone, user data, installation or network."""
from pathlib import Path
import ast,hashlib,json,subprocess,sys
lifecycle=sys.argv[3:]==['--require-capture-lifecycle']
visit=sys.argv[3:]==['--require-voice-visit']
draft=sys.argv[3:]==['--require-voice-draft']
release=sys.argv[3:]==['--require-draft-release']
if len(sys.argv)!=3 and not (lifecycle or visit or draft or release):
    raise SystemExit('usage: run.py PROJECT NEW_OUTPUT_DIRECTORY [--require-capture-lifecycle | --require-voice-visit | --require-voice-draft | --require-draft-release]')
project,out=map(lambda x:Path(x).resolve(),sys.argv[1:3]); out.mkdir(parents=True,exist_ok=False)
here=Path(__file__).resolve().parent; src=project/'android/app/src/main/java/org/wangshu/ime'
s=(src/'WangshuIme.java').read_text(encoding='utf-8'); skin=(src/'KeyboardSkin.java').read_text(encoding='utf-8')
def take(text,prefix):
 assert text.count(prefix)==1,(prefix,text.count(prefix))
 start=text.index(prefix); brace=text.index('{',start); depth=1;end=brace+1
 while depth:
  depth+=(text[end]=='{')-(text[end]=='}');end+=1
 return text[start:end]
signatures=[
    "@Override public void onWindowHidden(", "@Override public void onFinishInputView(",
    "@Override public void onFinishCandidatesView(", "@Override public void onFinishInput(",
    "@Override public void onUnbindInput(", "@Override public void onBindInput(",
    "@Override public void onViewClicked(",
    "@Override public void onStartInputView(",
    "private void resetFocusedInput(",
    "private void retireInputTarget(",
    "private int refreshInputProtection(",
    "private void protectInputType(",
    "private void observeVoiceSelection(",
    "private boolean toolbarVoiceCurrent(", "private boolean acceptToolbarVoice(",
    "private void startVoice(", "private void startBundledVoice(", "private void failToolbarVoice(",
    "private void completeToolbarVoice(",
    "private static final class EntryField",
 'private static boolean voiceComposingSpan(', 'private static CharSequence voiceNeighbor(',
 'private boolean verifyVoiceTarget(', 'private boolean showVoiceUndo(', 'private void undoVoiceInsertion(', 'private void refreshCompositionStatus(',
 '@Override public void onUpdateSelection(', 'private void discardPreedit()',
 'private final class HeldVoice', 'private static final class ToolbarVoice', 'private HeldVoice ownedVoice(',
 'private void createVoiceHold()', 'private String heldVoiceReviewReason(', 'private boolean hasVoiceWork()',
 'private void cancelHoldForOtherInput()', 'private void clearVoiceUndo(',
 'private SplitSelection.Snapshot voiceSnapshot(', 'private boolean hostReportsComposing(',
 'private SplitSelection.Snapshot writableSnapshot(', 'static SplitSelection.Snapshot connectionSnapshot(InputConnection editor){',
 'private static SplitSelection.Snapshot connectionSnapshot(', 'static boolean sameVoiceSnapshot(',
 'static boolean voiceCommitVisible(', 'private boolean voiceScope(', 'private boolean voiceWriteCurrent(',
 'private boolean voiceResultCurrent(', 'private void showVoiceReview(', 'private void attemptVoiceCommit(',
 'private void dispatchVoiceCommit(', 'private void insertVoiceReview(', 'private boolean releaseDeviceRecognizer(',
 'private void cancelVoice()', 'private void voiceToolState(',
]
if "private final class VoiceUndoTouch " in s:
    signatures.extend(["private final class VoiceUndoTouch ", "@Override public void onUpdateCursorAnchorInfo("])
if "private void warnCaptureCleanup(" in s:
    signatures.append("private void warnCaptureCleanup(")

signatures.extend(["static class UndoLabelBinding ", "static TextView createUndoLabel("])
signatures += ['private final class CursorWatch ', 'private boolean observeTypingAnchor(']
signatures.append('private void showPositionReview(')
parts={sig:take(s,sig) for sig in signatures}
actions=src/'EditorActions.java'
parts['static boolean validUtf16(']=take(actions.read_text(encoding='utf-8'),'static boolean validUtf16(')
template=(here/'VoiceSafetyChecks.java.in').read_text(encoding='utf-8')
if "private static final class ToolbarOpening" in s:
    parts["toolbar opening"]=take(s,"private static final class ToolbarOpening")
    template=template.replace('/* PRODUCTION */',parts["toolbar opening"]+'\nprivate ToolbarOpening toolbarOpening;\n/* PRODUCTION */')
if "private final class VoiceUndoTouch " in s:
    member = "private final VoiceUndoTouch voiceUndoTouch = new VoiceUndoTouch();"
    assert s.count(member) == 1
    template = template.replace("/* PRODUCTION */", member + "\n/* PRODUCTION */")
template=template.replace('/* UTF16 */',parts['static boolean validUtf16('])
template=template.replace('/* PRODUCTION */','\n'.join(parts[sig] for sig in signatures))
template=template.replace('/* SKIN */',take(skin,'static void tool(').replace('Context c','VoiceContext c'))
java=out/'WangshuIme.java'; java.write_text(template,encoding='utf-8')
stub=out/'android/icu/text/BreakIterator.java';stub.parent.mkdir(parents=True);stub.write_text(r'''package android.icu.text;import java.util.*;import java.util.regex.*;public final class BreakIterator {private final ArrayList<Integer> points=new ArrayList<>();public static BreakIterator getCharacterInstance(Locale l){return new BreakIterator();}public void setText(String s){points.clear();points.add(0);Matcher m=Pattern.compile("\\X").matcher(s);while(m.find())points.add(m.end());}public boolean isBoundary(int p){return points.contains(p);}}''')
color=out/'android/graphics/Color.java';color.parent.mkdir(parents=True);color.write_text('package android.graphics;public final class Color {public static final int TRANSPARENT=0;}')
editor_runner=here.parent/'editor-boundary-20261103/run.py'
scope=ast.parse(editor_runner.read_text(encoding='utf-8'))
table=ast.literal_eval(next(node.value for node in scope.body if isinstance(node,ast.Assign)
                            and any(isinstance(name,ast.Name) and name.id=='stubs' for name in node.targets)))
span=out/'android/text/Spanned.java'
span.parent.mkdir(parents=True)
span.write_text(table['android/text/Spanned.java'],encoding='utf-8')
sources=[java,stub,color,span,src/'PreeditSelection.java',src/'VoiceHoldController.java',src/'SplitSelection.java',src/'VoiceCommitUndo.java']
sources.append(src/'EnterSequenceTracker.java')  # CursorWatch owns a separate physical Delete sequence.
# A shared complete-snapshot helper, when present, is compiled unmodified.
for name in ['ExtractedTextSnapshot.java','EditorSnapshot.java','FullTextSnapshot.java']:
 if (src/name).exists():sources.append(src/name)
inputs=[src/'WangshuIme.java',src/'KeyboardSkin.java',actions,editor_runner,here/'run.py',here/'VoiceSafetyChecks.java.in',*sources]
receipt={'scope':'Extracted production voice adapter, snapshot/commit/cancel/toolbar methods, actual VoiceHoldController and KeyboardSkin.tool body; synthetic InputConnection/recognizer/drawables. No Android, Chrome, microphone, native renderer, device or real data. Java regex \\X models boundaries, not Android ICU.','source_sha256':{str(p):hashlib.sha256(p.read_bytes()).hexdigest() for p in inputs},'fragments_sha256':{n:hashlib.sha256(v.encode()).hexdigest() for n,v in parts.items()},'success':False,'commands':[]}
entry='org.wangshu.ime.WangshuIme'+('$CaptureLifecycle' if lifecycle else '$VoiceVisit' if visit else '$VoiceDraft' if draft else '$VoiceDraftRelease' if release else '')
receipt['entry']=entry
for name,cmd in [('compile',['java','-XX:-UsePerfData','-m','jdk.compiler/com.sun.tools.javac.Main','-encoding','UTF-8','-d',str(out/'classes'),*map(str,sources)]),('run',['java','-XX:-UsePerfData','-cp',str(out/'classes'),entry])]:
 r=subprocess.run(cmd,capture_output=True,text=True,encoding='utf-8');(out/(name+'.txt')).write_text(r.stdout+r.stderr,encoding='utf-8');print(r.stdout+r.stderr,end='');receipt['commands'].append({'name':name,'returncode':r.returncode})
 if r.returncode:break
receipt['success']=r.returncode==0
if lifecycle:
    rows=[line for line in r.stdout.splitlines() if line.startswith(('PASS capture-lifecycle ','FAIL capture-lifecycle '))]
    receipt['lifecycle']=rows
    receipt['success'] &= len(rows)==56 and len({row.split()[2] for row in rows})==56 and all(row.startswith('PASS ') for row in rows)
if visit:
    rows=[line for line in r.stdout.splitlines() if line.startswith(('PASS voice-visit ','FAIL voice-visit '))]
    receipt['visit']=rows
    receipt['success'] &= len(rows)==240 and len({row.split()[2] for row in rows})==240 and all(row.startswith('PASS ') for row in rows)
if draft:
    rows=[line for line in r.stdout.splitlines() if line.startswith(('PASS voice-draft ','FAIL voice-draft '))]
    receipt['draft']=rows
    receipt['success'] &= len(rows)==32 and len({row.split()[2] for row in rows})==32 and all(row.startswith('PASS ') for row in rows)
if release:
    rows=[line for line in r.stdout.splitlines() if line.startswith(('PASS draft-release ','FAIL draft-release '))]
    receipt['release']=rows
    receipt['success'] &= len(rows)==24 and len({row.split()[2] for row in rows})==24 and all(row.startswith('PASS ') for row in rows)
(out/'RESULT.json').write_text(json.dumps(receipt,indent=2)+'\n');sys.exit(0 if receipt['success'] else 1)
