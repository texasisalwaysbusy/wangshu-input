#!/usr/bin/env python3
"""Compile production editing classes with explicit synthetic Android boundaries."""
from pathlib import Path
import argparse, hashlib, json, subprocess, sys
p=argparse.ArgumentParser(description=__doc__);p.add_argument('project',type=Path);p.add_argument('output',type=Path);p.add_argument('--editor-source',type=Path)
p.add_argument('--require-live-range',action='store_true')
p.add_argument('--unicode-vectors', type=Path)
p.add_argument('--jni-library', type=Path, help='Trusted host build of grapheme_jni.cpp')
p.add_argument('--jni-sha256')
args=p.parse_args()
native_options = [args.unicode_vectors, args.jni_library, args.jni_sha256]
if any(native_options) and not all(native_options):
    p.error('Supply the vectors, the host JNI library and its SHA-256 together')
java_options = ['-XX:-UsePerfData']
if args.jni_library:
    library = args.jni_library.resolve(strict=True)
    expected = {'win32': 'wangshuime.dll', 'darwin': 'libwangshuime.dylib'}.get(
        sys.platform, 'libwangshuime.so')
    if library.name != expected or hashlib.sha256(library.read_bytes()).hexdigest() != args.jni_sha256:
        p.error('Unexpected JNI library name or content')
    vectors = args.unicode_vectors.resolve(strict=True)
    if hashlib.sha256(vectors.read_bytes()).hexdigest() != (
            'e2d134d2c52919bace503ebb6a551c1855fe1a1faec18478c78fff254a1793ec'):
        p.error('Expected Unicode 17.0.0 GraphemeBreakTest.txt')
    java_options += ['-Xcheck:jni', '-Djava.library.path=' + str(library.parent)]
root=args.project.resolve();out=args.output.resolve();out.mkdir(parents=True,exist_ok=False)
here=Path(__file__).resolve().parent;src=root/'android/app/src/main/java/org/wangshu/ime'
ime_source=(src/'WangshuIme.java').read_text();accessor='int editorSession(){return inputSession;}'
if ime_source.count(accessor)!=1:raise RuntimeError('missing or ambiguous production editor-session accessor')
def check_selection_reset(source, lifecycle):
    marker = 'public void ' + lifecycle + '('
    if source.count(marker) != 1:
        raise RuntimeError('missing or ambiguous lifecycle: ' + lifecycle)
    opening = source.index('{', source.index(marker))
    depth = 1
    for index in range(opening + 1, len(source)):
        depth += (source[index] == '{') - (source[index] == '}')
        if not depth:
            body = source[opening + 1:index]
            if 'editorActions.reset();' in body:
                return
            break
    raise RuntimeError('missing lifecycle selection reset: ' + lifecycle)


for lifecycle in ('onStartInput', 'onFinishInput', 'onWindowHidden', 'onDestroy'):
    check_selection_reset(ime_source, lifecycle)
editor_source=args.editor_source.resolve() if args.editor_source else src/'EditorActions.java'
editor_copy=out/'production/EditorActions.java';editor_copy.parent.mkdir();editor_copy.write_bytes(editor_source.read_bytes())
stubs={
'android/os/Build.java':'''package android.os;
public final class Build {public static final class VERSION {public static int SDK_INT=36;}}''',
'android/view/inputmethod/SurroundingText.java':'''package android.view.inputmethod;
public final class SurroundingText {
    final CharSequence text;
    final int start, end, offset;
    public SurroundingText(CharSequence text, int start, int end, int offset) {
        this.text=text; this.start=start; this.end=end; this.offset=offset;
    }
    public CharSequence getText(){return text;}
    public int getSelectionStart(){return start;}
    public int getSelectionEnd(){return end;}
    public int getOffset(){return offset;}
}''',
'android/icu/text/BreakIterator.java':r'''package android.icu.text;import java.util.*;import java.util.regex.*;public final class BreakIterator {public static final int DONE=-1;private final ArrayList<Integer> points=new ArrayList<>();public static BreakIterator getCharacterInstance(Locale l){return new BreakIterator();}public void setText(String s){points.clear();points.add(0);Matcher m=Pattern.compile("\\X").matcher(s);while(m.find())points.add(m.end());}public boolean isBoundary(int p){return points.contains(p);}public int preceding(int p){int result=DONE;for(int x:points){if(x>=p)break;result=x;}return result;}public int following(int p){for(int x:points)if(x>p)return x;return DONE;}}''',
'android/os/Looper.java':'''package android.os;public final class Looper {private static final Looper MAIN=new Looper();private static final Thread OWNER=Thread.currentThread();public static Looper getMainLooper(){return MAIN;}public static Looper myLooper(){return Thread.currentThread()==OWNER?MAIN:null;}}''',
'android/os/SystemClock.java':'''package android.os;public final class SystemClock {public static long uptimeMillis(){return 1;}}''',
'android/text/Spanned.java':'''package android.text;public interface Spanned extends CharSequence {int SPAN_COMPOSING=256;Object[] getSpans(int s,int e,Class<?> c);int getSpanFlags(Object o);}''',
'android/view/KeyEvent.java':'''package android.view;public final class KeyEvent {public static final int META_SHIFT_ON=1,ACTION_DOWN=0,ACTION_UP=1;public final int action;public KeyEvent(long d,long e,int a,int c,int r,int m){action=a;}}''',
'android/view/inputmethod/ExtractedText.java':'''package android.view.inputmethod;public final class ExtractedText {public CharSequence text;public int startOffset,partialStartOffset=-1,partialEndOffset=-1,selectionStart,selectionEnd;}''',
'android/view/inputmethod/ExtractedTextRequest.java':'''package android.view.inputmethod;public final class ExtractedTextRequest {public int hintMaxChars,hintMaxLines,flags;
 public String capForTest(String value) {
  int end=Math.min(value.length(),hintMaxChars);
  if(end>0&&end<value.length()&&Character.isSurrogatePair(value.charAt(end-1),value.charAt(end)))end--;
  int offset=0;
  for(int line=0;line<hintMaxLines;line++){
   int newline=value.indexOf((char)10,offset);
   if(newline<0||newline>=end)return value.substring(0,end);
   offset=newline+1;
  }
  return value.substring(0,offset);
 }
}''',
'android/view/inputmethod/InputConnection.java':'''package android.view.inputmethod;import android.view.KeyEvent;public interface InputConnection {int GET_TEXT_WITH_STYLES=1;default SurroundingText getSurroundingText(int left,int right,int flags){return null;}default ExtractedText getExtractedText(ExtractedTextRequest r,int f){return null;}default CharSequence getSelectedText(int f){return null;}default CharSequence getTextBeforeCursor(int n,int f){return null;}default CharSequence getTextAfterCursor(int n,int f){return null;}default boolean setSelection(int s,int e){return false;}default boolean commitText(CharSequence v,int p){return false;}default boolean deleteSurroundingText(int b,int a){return false;}default boolean deleteSurroundingTextInCodePoints(int b,int a){return false;}default boolean sendKeyEvent(KeyEvent e){return false;}default boolean performContextMenuAction(int id){return false;}default boolean finishComposingText(){return false;}default boolean beginBatchEdit(){return false;}default boolean endBatchEdit(){return false;}}''',
'android/R.java':'''package android;public final class R {public static final class id {public static final int selectAll=1,copy=2,cut=3,paste=4;}}''',
'org/wangshu/ime/WangshuIme.java':'''package org.wangshu.ime;import android.view.inputmethod.InputConnection;final class WangshuIme {InputConnection connection;int inputSession=1;Runnable onConnection;ACCESSOR boolean restricted;public boolean privateInput(){return restricted;}java.util.function.BooleanSupplier editorFieldGuard(){return ()->true;}InputConnection getCurrentInputConnection(){InputConnection old=connection;if(onConnection!=null){Runnable r=onConnection;onConnection=null;r.run();}return old;}}'''
}
files=[]
stubs['org/wangshu/ime/WangshuIme.java']=stubs['org/wangshu/ime/WangshuIme.java'].replace('ACCESSOR',accessor)
stubs['android/view/inputmethod/EditorInfo.java']='package android.view.inputmethod;public class EditorInfo {}'
for name,value in stubs.items():
 target=out/'stubs'/name;target.parent.mkdir(parents=True,exist_ok=True);target.write_text(value,encoding='utf-8');files.append(target)
files += [editor_copy,*[src/name for name in ('BeforeCaretEditor.java','EmojiSelection.java',
                                            'EmojiCatalog.java','EmojiPinyin.java','EmojiSearchQuery.java')]]
files += [here/'EditorBoundaryChecks.java',here/'BeforeCaretBoundaryChecks.java',here/'SymbolBoundaryChecks.java']
files.append(src/'GraphemeMap.java')
if args.jni_library:
    files += [src/'GraphemeSource.java', here/'UnicodeEditingChecks.java', here/'UnicodeBridgeChecks.java']
else:
    files.append(here/'GraphemeSource.java')
receipt={'scope':'Production classes with synthetic InputConnection, service/session, Looper and Java regex \\X boundary adapter. NOT Android/editor, APK, phone or Windows acceptance. No user data.','Android':'NOT_RUN','editor_source':str(editor_source),'editor_source_sha256':hashlib.sha256(editor_source.read_bytes()).hexdigest(),'ime_source_sha256':hashlib.sha256((src/'WangshuIme.java').read_bytes()).hexdigest(),'extracted_accessor':accessor,'boundary_adapter':'Java regex \\X; no native Unicode test','sources':{str(x):hashlib.sha256(x.read_bytes()).hexdigest() for x in files},'commands':[],'success':False}
if args.jni_library:
    receipt.update(scope='Shared Unicode core via host JNI and synthetic editor. Android NOT_RUN.',
                   boundary_adapter='grapheme_jni.cpp', jni_sha256=args.jni_sha256,
                   vectors_sha256=hashlib.sha256(vectors.read_bytes()).hexdigest())
def run(name,cmd):
 r=subprocess.run([str(x) for x in cmd],capture_output=True,text=True,encoding='utf-8',errors='replace');(out/(name+'.txt')).write_text(r.stdout+r.stderr,encoding='utf-8');print(r.stdout+r.stderr,end='');receipt['commands'].append({'name':name,'command':list(map(str,cmd)),'returncode':r.returncode});return r.returncode==0
try:
 if run('compile',['java','-m','jdk.compiler/com.sun.tools.javac.Main','-encoding','UTF-8','-source','17','-target','17','-d',out/'classes',*files]):
  receipt['liveRange']=args.require_live_range
  passed=[run(name,['java',*java_options,'-cp',out/'classes','org.wangshu.ime.'+name,
                    *(['--require-live-range'] if args.require_live_range and name=='EditorBoundaryChecks' else [])]) for name in ('EditorBoundaryChecks','BeforeCaretBoundaryChecks','SymbolBoundaryChecks')]
  if args.jni_library:
      passed.append(run('UnicodeEditingChecks', ['java', *java_options, '-cp', out/'classes',
                    'org.wangshu.ime.UnicodeEditingChecks', vectors]))
      bridge = 'org.wangshu.ime.UnicodeBridgeChecks'
      passed.append(run('UnicodeBridgeLoaded', ['java', *java_options, '-cp', out/'classes', bridge]))
      empty = out/'no-library'
      empty.mkdir()
      passed.append(run('UnicodeBridgeMissing', ['java', '-XX:-UsePerfData',
                    '-Djava.library.path=' + str(empty), '-cp', out/'classes', bridge, 'missing']))
  receipt['success']=all(passed)
finally:(out/'RESULT.json').write_text(json.dumps(receipt,indent=2)+'\n',encoding='utf-8')
sys.exit(0 if receipt['success'] else 1)
