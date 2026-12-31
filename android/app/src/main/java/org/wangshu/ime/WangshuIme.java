package org.wangshu.ime;

import android.Manifest;
import android.content.*;
import android.content.pm.PackageManager;
import android.graphics.Color;
import android.inputmethodservice.InputMethodService;
import android.os.*;
import android.speech.*;
import android.text.InputType;
import android.view.*;
import android.view.inputmethod.*;
import android.widget.*;
import java.util.*;
import java.util.function.BooleanSupplier;

/** OS-bound keyboard, not an overlay or a text-entry web application. */
public final class WangshuIme extends InputMethodService implements PersonalPanel.Host {
    @Override public android.content.SharedPreferences getSharedPreferences(String name,int mode){return AppPreferences.managed(name)?AppPreferences.open(this,name):super.getSharedPreferences(name,mode);}

    private LinearLayout root,keys,candidates,voiceReviewPanel,toolbar,candidateLine,mathSuggestionBar,phraseSuggestionBar;
    private MathAssociation mathAssociation;
    private PersonalPhraseAssociation phraseAssociation;
    private TextView composition,expandedSummary;
    private CandidateScrollPosition candidateScroll;
    private final StringBuilder buffer=new StringBuilder();
    private boolean english=false,password=false,math=false,numbers=false;
    private boolean pendingCommitInFlight;
    private final PreeditSelection preeditSelection=new PreeditSelection();
    private InputConnection preeditOwner;
    private EntryField preeditField;
    private SplitSelection.Snapshot preeditSnapshot;
    private final EditorActions editorActions=new EditorActions(this);
    private boolean editing=false,phrasesOpen=false;
    private PersonalPanel personalPanel;
    private ClipboardManager clipboardManager;private boolean clipboardListening,suppressClipboardUntilChange,clipboardPausedWarned;private String lastClipboardText;
    private ClipboardManager.OnPrimaryClipChangedListener clipboardListener;
    private Object clipboardRegistration;
    private boolean clipboardUnregisterUncertain;
    private final SharedPreferences.OnSharedPreferenceChangeListener clipboardPreferences=(p,k)->{syncClipboard();if(phrasesOpen)rebuild();};
    private int caseMode=0; // lowercase -> next letter uppercase -> caps lock
    private int page=0;
    private String[] current=new String[0];
    private CandidatePages candidatePages;
    private String candidateInput;
    private Map<String, PersonalStore.PinyinOrigin> candidatePersonal;
    private Set<FuzzyPinyin.Pair> candidateRules;
    private int candidateSession=-1,candidateModes=-1;
    private boolean currentPageFuzzy,shownFuzzy,shownDictionaryReady;
    private long candidateLearningRevision=-1,shownLearningRevision=-1;
    private String[] candidateLearned;
    private boolean learningWriteWarned,learningOwnerDestroyed;
    private void learningDone(LearningStore.Outcome outcome,int session,boolean manual){
        if(outcome==LearningStore.Outcome.CANCELLED&&!manual)return;
        java.lang.ref.WeakReference<WangshuIme> owner=new java.lang.ref.WeakReference<>(this);
        keyHandler.post(()->{WangshuIme live=owner.get();if(live==null||live.learningOwnerDestroyed)return;
            if(session!=live.inputSession)return;
            if(outcome==LearningStore.Outcome.FAILED||outcome==LearningStore.Outcome.REJECTED||
                    outcome==LearningStore.Outcome.CAPACITY_BLOCKED)live.showLearningNotice();
            if(manual&&outcome==LearningStore.Outcome.CHANGED)live.toast("个人排序已确认保存");
            else if(manual&&outcome==LearningStore.Outcome.UNCHANGED)live.toast("个人排序已是所选状态");
            else if(manual&&outcome==LearningStore.Outcome.CANCELLED)live.toast("个人排序已变化，请重新选择");
            live.clearCandidatePages();
            live.refresh();
        });
    }
    private void showLearningNotice(){LearningStore.Outcome notice=LearningStore.takeNotice();if(notice==null)return;learningWriteWarned=true;toast(notice==LearningStore.Outcome.REJECTED?"个人排序任务已满，文字不会重试":notice==LearningStore.Outcome.CAPACITY_BLOCKED?"固定候选已达容量上限，请先取消固定部分词":"个人排序未确认，文字不会重试；可在设置查看");}
    private LearningStore.Completion learningCompletion(int session,boolean manual){java.lang.ref.WeakReference<WangshuIme> owner=new java.lang.ref.WeakReference<>(this);return outcome->{WangshuIme live=owner.get();if(live!=null)live.learningDone(outcome,session,manual);};}
    private long learningRevision(){if(privateInput())return -1;try{return LearningStore.get(this).revision();}catch(java.io.IOException unavailable){return -1;}}
    private String[] learnedCandidates(String key){if(privateInput())return new String[0];try{return LearningStore.get(this).candidates(key,System.currentTimeMillis());}catch(java.io.IOException|IllegalArgumentException unavailable){return new String[0];}}
    private long candidateRevision=-1,shownRevision=-1,shownGeneration;
    private String shownInput="";
    private int shownSession=-1,shownPage=-1,shownModes=-1;
    private Set<FuzzyPinyin.Pair> shownRules=Collections.emptySet();
    private int candidateModes(){return (english?1:0)|(password?2:0)|(math?4:0)|(numbers?8:0);}
    private long personalRevision(){try{return PersonalStore.get(this).revision();}catch(java.io.IOException unavailable){return -1;}}
    private void snapshotCandidateDisplay(){shownGeneration++;shownInput=buffer.toString();shownPage=page;shownSession=inputSession;shownModes=candidateModes();shownFuzzy=currentPageFuzzy;shownLearningRevision=candidatePages==null?learningRevision():candidateLearningRevision;shownRevision=candidateRevision;shownRules=candidateRules!=null?candidateRules:FuzzySettingsActivity.enabledPairs(this);}
    private Runnable displayedCandidate(int index){long generation=shownGeneration;return ()->chooseBound(index,generation);}
    private SpeechRecognizer recognizer;
    private ToolbarVoice toolbarVoice;
    private ToolbarOpening toolbarOpening;
    private OfflineVoice.Task offlineTask;
    private long voiceCaptureSequence;
    private String voiceReview=null,voiceState="";
    private ImageButton voiceButton,hideButton;
    private Button candidateToggle;
    private boolean expandedCandidates=false;
    private int inputSession=0;
    private int composingSession;
    private boolean hostComposing;
    private final Handler keyHandler=new Handler(Looper.getMainLooper());
    private BackspaceGesture backspaceGesture;
    private BeforeCaretEditor beforeCaret;
    private BeforeCaretEditor.Preview prefixPreview;
    private TextView deleteHint;
    private View deleteKey;
    private VoiceHoldController voiceHold;
    private VoiceHoldTouchSurface inputSurface;
    private LandscapeKeyboardViewport landscapeViewport;
    private VoiceHoldOverlay voiceOverlay;
    private HeldVoice heldVoice;
    private VoiceCommitUndo voiceUndo;
    private VoiceCommitUndo checkingVoiceUndo;
    private int pendingVoiceCaret = -1;
    private int reviewSession=-1;
    private InputConnection reviewConnection;
    private String voiceReviewReason="";
    private boolean reviewCanInsert=true;
    private boolean voiceCommitInFlight;
    private InputConnection voiceCommitOwner;
    private long voiceReviewRevision;
    private String symbolCategory=SymbolPanelCatalog.DEFAULT_CATEGORY, emojiCategory="笑脸";
    private EmojiCatalog.Kind emojiSearchKind;
    private EmojiPanel.Search emojiSearchView;
    private boolean emojiFavoritesOpen;
    private int keySurfaceSession = -1;
    private EntryField keySurfaceField;
    private long emojiViewGeneration=0, emojiSelectionRevision=0;
    private final EmojiScrollMemory emojiScrollMemory=new EmojiScrollMemory();
    private HorizontalScrollView emojiOuterScroll,emojiTabsScroll;private ScrollView emojiItemsScroll;private EmojiScrollMemory.Offsets emojiPendingOffsets;
    private long emojiScrollSession;private String emojiScrollSymbol="",emojiScrollCategory="";
    private int dp(int n){return (int)(n*getResources().getDisplayMetrics().density+.5f);}
    private boolean compact() {
        return LandscapeKeyboardViewport.usesCompactLayout(getResources().getConfiguration());
    }
    private int keyHeight(){return compact()?30:48;}
    private int candidateTextSizeSp(){return CandidateTextSize.sizeSp(compact(),CandidateTextSize.read(()->getSharedPreferences("keyboard",0).getInt("candidateFontDelta",CandidateTextSize.DEFAULT)));}
    @Override public boolean onEvaluateFullscreenMode(){return false;}
    @Override public void onConfigureWindow(Window window,boolean fullscreen,boolean candidatesOnly){super.onConfigureWindow(window,false,candidatesOnly);window.setLayout(-1,-2);}
    @Override public void onCreate(){super.onCreate();learningOwnerDestroyed=false;java.lang.ref.WeakReference<WangshuIme> learningOwner=new java.lang.ref.WeakReference<>(this);LearningStore.prepare(this,()->{WangshuIme live=learningOwner.get();if(live!=null)live.keyHandler.post(()->{WangshuIme current=learningOwner.get();if(current!=null&&!current.learningOwnerDestroyed){current.clearCandidatePages();current.refresh();}});});createVoiceHold();createBackspace();createMathAssociation();createPhraseAssociation();personalPanel=new PersonalPanel(this);clipboardManager=(ClipboardManager)getSystemService(CLIPBOARD_SERVICE);getSharedPreferences("clipboard",0).registerOnSharedPreferenceChangeListener(clipboardPreferences);new Thread(()->{try{DataFiles.initialize(this);new Handler(Looper.getMainLooper()).post(this::rebuild);}catch(Exception|LinkageError e){new Handler(Looper.getMainLooper()).post(()->{rebuild();toast("词典未加载，英文键仍可用；请打开设置查看状态");});}},"ime-data-load").start();}
    @Override public View onCreateInputView(){
        cursorWatch.discardDraft();
        if (inputSurface != null) inputSurface.retire();
        if(voiceHold!=null)voiceHold.cancel(VoiceHoldController.CancelReason.WINDOW_CHANGED);
        cancelBackspace();if(mathAssociation!=null)mathAssociation.clear();if(beforeCaret!=null)beforeCaret.invalidate();
        inputSurface=new VoiceHoldTouchSurface(this);inputSurface.controller(voiceHold);inputSurface.backspaceController(backspaceGesture);
        root=column();
        root.setBackgroundColor(getColor(R.color.paper));
        root.setPadding(dp(4),dp(3),dp(4),dp(3));
        landscapeViewport=new LandscapeKeyboardViewport(this);
        landscapeViewport.setKeyboard(root);
        inputSurface.addView(landscapeViewport,new android.widget.FrameLayout.LayoutParams(-1,-2));
        voiceOverlay=null;
        rebuild();inputSurface.requestApplyInsets();return inputSurface;
    }
    // A host can reuse both the connection and the EditorInfo object for
    // different fields. Publish an immutable identity only after input starts.
    private EntryField voiceField;
    private String voiceConnectionId;
    private String localEditConnectionId;
    private int positionSession = -1;
    private final CursorWatch cursorWatch = new CursorWatch();
    private int hiddenPositionSession = -1;
    private String typingConnectionId;

    // Only our process can use the direct receiver. A peer flavor can
    // advertise the same protocol, but is still an external editor.
    private void bindPosition(int session, EditorInfo info, String token) {
        positionSession = session;
        localEditConnectionId = token;
        String link = token != null && (getPackageName().equals(info.packageName)
                || VoiceEditChannel.fieldAvailable(token)) ? token : null;
        typingConnectionId = link;
        preeditSelection.watchField(link == null ? null : () -> VoiceEditChannel.unchangedField(link));
    }

    private static boolean passwordType(int inputType) {
        int type = inputType & InputType.TYPE_MASK_CLASS;
        int variation = inputType & InputType.TYPE_MASK_VARIATION;
        return (type == InputType.TYPE_CLASS_TEXT
                && (variation == InputType.TYPE_TEXT_VARIATION_PASSWORD
                    || variation == InputType.TYPE_TEXT_VARIATION_VISIBLE_PASSWORD
                    || variation == InputType.TYPE_TEXT_VARIATION_WEB_PASSWORD))
                || (type == InputType.TYPE_CLASS_NUMBER && variation == InputType.TYPE_NUMBER_VARIATION_PASSWORD);
    }

    // View callbacks and the live editor can disagree while focus changes.
    // A password hint takes effect immediately. Only a new input session
    // may restore ordinary composition and personalized data access.
    private void protectInputType(EditorInfo info) {
        if (info == null || !passwordType(info.inputType)) return;
        password = true;
        numbers = (info.inputType & InputType.TYPE_MASK_CLASS) == InputType.TYPE_CLASS_NUMBER;
        math = false;
        suppressClipboardUntilChange = true;
    }

    @Override public void onStartInput(EditorInfo info, boolean restarting) {
        int session = ++inputSession;
        String local = VoiceEditChannel.editConnection(info);
        bindPosition(session, info, local);
        voiceConnectionId = null;
        voiceField = null;
        EntryField opening = new EntryField(info);
        int type = opening.type & InputType.TYPE_MASK_CLASS;
        password = passwordType(opening.type);
        numbers = type == InputType.TYPE_CLASS_NUMBER || type == InputType.TYPE_CLASS_PHONE;
        if (password) suppressClipboardUntilChange = true;
        clearEmojiSearch();
        discardPreedit();
        preeditSelection.reset(info.initialSelStart, info.initialSelEnd);
        stopClipboard();
        if (session != inputSession) return;
        super.onStartInput(info, restarting);
        if (session != inputSession) return;
        if (phraseAssociation != null) phraseAssociation.clear();
        LearningStore.cancelPendingAutomatic();
        emojiScrollMemory.reset(session);
        editing = false;
        phrasesOpen = false;
        if (personalPanel != null) personalPanel.resetSplit();
        editorActions.reset();
        cancelVoice();
        if (session != inputSession) return;
        cursorWatch.stop();
        if (session != inputSession) return;
        protectInputType(getCurrentInputEditorInfo());
        math = false;
        if (voiceHold != null) voiceHold.bindInputSession(session);
        if (session != inputSession) return;
        if (backspaceGesture != null) backspaceGesture.bind(session);
        if (beforeCaret != null) beforeCaret.invalidate();
        if (session != inputSession) return;
        if (privateInput()) suppressClipboardUntilChange = true;
        if (session != inputSession) return;
        voiceConnectionId = VoiceEditChannel.connection(info);
        voiceField = opening;
        cursorWatch.beforeView(session, opening);
        if (session != inputSession) return;
        rebuild();
        if (session == inputSession) syncClipboard();
        if (session == inputSession) requestOpeningPosition(session, opening);
    }

    // Ask only while the input surface is in use. A successful request
    // says nothing about delivery or the current selection. The existing
    // anchor path still treats reports as hints, never as edit permission.
    private final class CursorWatch {
        // Even the identity getters can reenter. Do not let a nested
        // confirmation use the old caret while a notice is being checked.
        boolean preeditNotice(EntryField origin) {
            if (origin == null) {
                RepeatField held = repeats;
                if (held != null) observeRepeat(held, getCurrentInputEditorInfo());
                return false;
            }
            BooleanSupplier allowed = origin.preeditCurrent;
            origin.preeditCurrent = () -> false;
            try {
                return retireChangedPreedit(origin, getCurrentInputEditorInfo(), null);
            } finally {
                origin.preeditCurrent = allowed;
            }
        }

        // A host can lend the same connection to another field and restore
        // the original metadata before the next key. Once we see that
        // transition, retire both the preedit and the actions that could
        // confirm it. An absent observation, layout or action change alone
        // does not identify another field.
        boolean retireChangedPreedit(EntryField origin, EditorInfo live, Object owner) {
            if (origin != preeditField) return true;
            if (origin == null) return false;
            boolean changed = origin.detached || (live != null && passwordType(live.inputType));
            if (!changed && live != null && origin.present) {
                changed = origin.id != live.fieldId
                        || !java.util.Objects.equals(origin.app, live.packageName)
                        || !java.util.Objects.equals(origin.field, live.fieldName)
                        || ((origin.options ^ live.imeOptions) & EditorInfo.IME_FLAG_NO_PERSONALIZED_LEARNING) != 0
                        || !java.util.Objects.equals(localEditConnectionId, VoiceEditChannel.editConnection(live));
            }
            if (!changed) {
                if (owner == null) owner = getCurrentInputConnection();
                if (origin != preeditField) return true;
                if (owner == null || preeditOwner == null || owner == preeditOwner) return false;
            }
            resetFocusedInput(live);
            return true;
        }

        private final class Request {
            final int session;
            final EntryField field;
            final InputConnection owner;
            boolean accepted;

            Request(int session, EntryField field, InputConnection owner) {
                this.session = session;
                this.field = field;
                this.owner = owner;
            }
        }

        // Mark the event before asking an editor anything. A reply may
        // deliver another report synchronously or even start another field.
        private long anchorSerial;

        boolean confirmsEarlierCaret(EntryField field, SplitSelection.Snapshot original) {
            int session = inputSession;
            long serial = anchorSerial;
            long notice = preeditSelection.noticeRevision();
            long revision = emojiSelectionRevision;
            long display = shownGeneration;
            BooleanSupplier allowed = field.preeditCurrent;
            if (password || !field.present || field.type == 0 || passwordType(field.type)
                    || (field.options & EditorInfo.IME_FLAG_NO_PERSONALIZED_LEARNING) != 0
                    || field.unsafeBoundary || hostReportsComposing() || !allowed.getAsBoolean()) return false;

            // Do not let a nested candidate or raw commit use this preedit
            // until the old caret has been checked against its original field.
            field.preeditCurrent = () -> false;
            try {
                InputConnection owner = getCurrentInputConnection();
                if (owner == null || owner != preeditOwner || field != preeditField
                        || session != inputSession || !field.matches(getCurrentInputEditorInfo())
                        || owner != getCurrentInputConnection() || field != preeditField
                        || session != inputSession || original != preeditSnapshot || password
                        || serial != anchorSerial || !preeditSelection.isLatestNotice(notice)) return false;
                SplitSelection.Snapshot now = connectionSnapshot(owner, true);
                return sameVoiceSnapshot(original, now) && session == inputSession
                        && owner == getCurrentInputConnection() && field.matches(getCurrentInputEditorInfo())
                        && owner == preeditOwner && field == preeditField && original == preeditSnapshot
                        && serial == anchorSerial && preeditSelection.isLatestNotice(notice)
                        && session == inputSession && revision == emojiSelectionRevision
                        && display == shownGeneration && !password && !hostReportsComposing()
                        && allowed.getAsBoolean();
            } catch (RuntimeException unavailable) {
                return false;
            } finally {
                field.preeditCurrent = allowed;
            }
        }

        // A reused view or a hardware keyboard may deliver the first action
        // before the view subscription starts. Check just that initial position
        // if the original field is still visible and has issued no later report.
        private int earlySession = -1;
        private long earlyNotice, earlyAnchor, earlyRevision;
        private java.lang.ref.WeakReference<InputConnection> earlyOwner;

        void beforeView(int session, EntryField field) {
            if (resumePrefix(session, field, null)) return;
            if (!eligible(session, field) || !isInputViewShown()) return;
            InputConnection owner = getCurrentInputConnection();
            if (owner == null || session != inputSession || field != voiceField) return;
            earlySession = session;
            earlyOwner = new java.lang.ref.WeakReference<>(owner);
            earlyNotice = preeditSelection.noticeRevision();
            earlyAnchor = anchorSerial;
            earlyRevision = preeditSelection.writeRevision();
        }

        private boolean checkingPosition;
        private int sampledSession = -1;
        private java.lang.ref.WeakReference<InputConnection> windowOwner;
        private boolean extractedWindow;
        private int unobservedSession = -1;
        private int withdrawnSession = -1, withdrawnCaret = -1;
        private int uncertainPrefixSession = -1;
        private int receiptSession = -1, receiptStart = -1, receiptEnd = -1;
        private long receiptNotice;
        private boolean receiptExtracted;
        private java.lang.ref.WeakReference<InputConnection> receiptOwner;
        private int waitingView = -1;
        private long unobservedNotice;
        private boolean warned;

        // A first direct key on an opaque editor is not permission to
        // replace a selection. Keep only manually typed printable ASCII,
        // never editor text, actions, clipboard or voice. A rendered button
        // must be pressed separately. Repeating a key cannot send the draft.
        private String draft = "";
        private long draftTicket;
        private Runnable expiry;
        private Runnable redact;
        private Runnable redrawDraft;
        private final EnterSequenceTracker draftDeletes = new EnterSequenceTracker();
        // Only local Delete uses a post-release marker. Never keep a typed key code here.
        private final EnterSequenceTracker releasedKeys = new EnterSequenceTracker();
        private final EnterSequenceTracker passedShortcuts = new EnterSequenceTracker();
        private final EnterSequenceTracker retiredKeys = new EnterSequenceTracker();

        // A held confirmation may have already cleared the preedit before
        // its first repeat arrives. Keep only numeric press tickets across
        // fields, never a character, editor contents or a strong connection.
        private final EnterSequenceTracker textKeys = new EnterSequenceTracker();
        private final class RepeatField {
            final int session = inputSession;
            final EnterSequenceTracker keys = new EnterSequenceTracker();
            final EntryField field;
            final java.lang.ref.WeakReference<InputConnection> owner;
            final java.lang.ref.WeakReference<Object> search;
            RepeatField(EntryField field, InputConnection owner, Object target) {
                // For private fields rely solely on the current session's
                // opening identity. Do not retain another metadata snapshot.
                this.field = password || (field.options & EditorInfo.IME_FLAG_NO_PERSONALIZED_LEARNING) != 0
                        ? null : field;
                this.owner = new java.lang.ref.WeakReference<>(owner);
                search = target == null ? null : new java.lang.ref.WeakReference<>(target);
            }
            boolean targets(Object target) {
                return search == null ? target == null : target != null && search.get() == target;
            }
            boolean sameField(EditorInfo live) {
                EntryField id = field == null ? voiceField : field;
                return session == inputSession && id != null && id.present && id.matches(live)
                        && java.util.Objects.equals(localEditConnectionId, VoiceEditChannel.editConnection(live));
            }
            boolean matches(InputConnection current, EditorInfo live) {
                return current != null && owner.get() == current && sameField(live);
            }
        }
        private RepeatField repeats;

        void observeRepeat(RepeatField held, EditorInfo live) {
            if (held == null || held != repeats) return;
            if (live != null && !held.sameField(live)) {
                repeats = null;
                return;
            }
            InputConnection now = getCurrentInputConnection();
            if (held == repeats && now != null && now != held.owner.get()) repeats = null;
        }

        void holdTextKey(int device, int code, long down, InputConnection owner, EditorInfo live,
                         EntryField field, Object search) {
            if (repeats == null || !repeats.matches(owner, live) || !repeats.targets(search))
                repeats = new RepeatField(field, owner, search);
            repeats.keys.own(device, code, down);
        }

        boolean releaseTextKey(int device, int code, long down) {
            boolean entered = textKeys.release(device, down);
            boolean live = repeats != null && repeats.keys.release(device, code, down);
            if (live && repeats.keys.isEmpty()) repeats = null;
            return entered || live;
        }

        private void retireReview() {
            Runnable cleanup = redact;
            redact = null;
            redrawDraft = null;
            if (cleanup != null) cleanup.run();
        }

        private boolean holding() {
            return !draft.isEmpty() && awaitingEvidence();
        }

        private void discardDraft() {
            consumeDraft();
            retireReview();
        }

        private void consumeDraft() {
            draft = "";
            ++draftTicket;
            if (expiry != null) keyHandler.removeCallbacks(expiry);
            expiry = null;
        }

        private boolean stage(InputConnection owner, String key, long revision, long composition) {
            if (!awaitingEvidence() || checkingPosition || buffer.length() != 0
                    || key.length() != 1 || key.charAt(0) < ' ' || key.charAt(0) > '~') return false;
            int session = inputSession;
            EntryField field = voiceField;
            long ticket = draftTicket;
            if (windowOwner == null || windowOwner.get() != owner || field == null) {
                if (holding()) discardDraft();
                return false;
            }
            checkingPosition = true;
            try {
                if (!liveOwner(session, field, owner)) {
                    if (ticket == draftTicket) discardDraft();
                    return false;
                }
                if (!awaitingEvidence() || field != voiceField
                        || ticket != draftTicket || session != inputSession || buffer.length() != 0
                        || revision != preeditSelection.writeRevision()
                        || composition != preeditSelection.compositionRevision()) return false;
                if (draft.length() >= 24) {
                    toast("待输入已满，请先核对或取消");
                    return true;
                }
                draft += key;
                ++draftTicket;
                if (expiry != null) keyHandler.removeCallbacks(expiry);
                // A correction changes the button ticket, never the deadline.
                expiry = new Runnable() {
                    @Override public void run() {
                        if (this != expiry) return;
                        discardDraft();
                        if (session == inputSession) refresh();
                    }
                };
                keyHandler.postDelayed(expiry, 30000);
                return true;
            } finally {
                checkingPosition = false;
            }
        }

        // A press that starts in the draft belongs there through release.
        // Even if cancelled or expired it cannot fall through to the editor.
        private Runnable captureDraftDelete() {
            if (!holding()) return null;
            int session = inputSession;
            long ticket = draftTicket;
            EntryField field = voiceField;
            return () -> {
                if (session != inputSession || ticket != draftTicket || checkingPosition
                        || pendingCommitInFlight || inputEntryInFlight || candidateChoiceInFlight) return;
                checkingPosition = true;
                try {
                    boolean valid;
                    try {
                        valid = windowOwner != null && liveOwner(session, field, windowOwner.get());
                    } catch (RuntimeException unavailable) {
                        valid = false;
                    }
                    if (session != inputSession || ticket != draftTicket) return;
                    if (!valid || field != voiceField || !holding() || draft.length() == 1) {
                        discardDraft();
                        return;
                    }
                    // stage() accepts a single printable ASCII character.
                    draft = draft.substring(0, draft.length() - 1);
                    ++draftTicket;
                    // Redraw just the local review, without asking for editor suggestions.
                    if (redrawDraft != null) redrawDraft.run();
                } finally {
                    checkingPosition = false;
                }
            };
        }

        private boolean repeatedCaret(InputConnection owner, BooleanSupplier verified, boolean window,
                                      int expected) {
            return repeatedPosition(owner, verified, window, expected, expected);
        }

        private boolean repeatedPosition(InputConnection owner, BooleanSupplier verified, boolean window,
                                         int expectedStart, int expectedEnd) {
            if (!verified.getAsBoolean()) return false;
            long first = window ? readPosition(owner) : -1;
            boolean fallback = first < 0;
            if (fallback) {
                if (!verified.getAsBoolean()) return false;
                first = readExtractedPosition(owner);
            }
            if (!verified.getAsBoolean() || first < 0) return false;
            int start = (int) (first >>> 32), end = (int) first;
            if (awaitingPrefix() && start != end && !differentSelection(start, end)) return false;
            if (expectedStart < 0 ? start != end : start != expectedStart || end != expectedEnd)
                return false;
            long second = fallback ? readExtractedPosition(owner) : readPosition(owner);
            if (!verified.getAsBoolean() || first != second) return false;
            rememberPosition(owner, first, fallback);
            if (awaitingPrefix()) {
                // A different connection can present the same field metadata.
                // Its receipt can resume this session, not clear the other one.
                InputConnection prior = prefixRisk.get();
                if (prior == owner || (prior == null && clickedAndMoved(start, end))) pendingPrefixes.remove(prefixRisk);
                clearPrefixClick();
                prefixRisk = null;
                uncertainPrefixSession = withdrawnSession = unobservedSession = -1;
                return true;
            }
            if (holding() || withdrawnSession == inputSession
                    || (awaitingEvidence() && waitingView != inputSession && receiptNotice > unobservedNotice)) {
                withdrawnSession = inputSession;
                withdrawnCaret = (int) first;
                unobservedNotice = receiptNotice;
            }
            return true;
        }

        // This is an independent user action. Bind both observations to the
        // original field and one uninterrupted caret. A range is never valid.
        private boolean submit(long ticket, java.util.function.BiPredicate<InputConnection, String> send) {
            if (checkingPosition || ticket != draftTicket || !holding() || windowOwner == null) return false;
            int session = inputSession;
            InputConnection owner = windowOwner.get();
            EntryField field = voiceField;
            long serial = anchorSerial;
            long display = shownGeneration;
            long revision = preeditSelection.writeRevision();
            long notice = preeditSelection.noticeRevision();
            long composition = preeditSelection.compositionRevision();
            long surface = generation;
            BooleanSupplier current = () -> session == inputSession && ticket == draftTicket
                    && field == voiceField && holding() && buffer.length() == 0 && display == shownGeneration
                    && surface == generation && serial == anchorSerial && notice == preeditSelection.noticeRevision()
                    && revision == preeditSelection.writeRevision()
                    && composition == preeditSelection.compositionRevision() && !preeditSelection.publishing();
            BooleanSupplier verified = () -> {
                if (!current.getAsBoolean()) return false;
                if (liveOwner(session, field, owner)) return current.getAsBoolean();
                if (ticket == draftTicket) discardDraft();
                return false;
            };
            checkingPosition = true;
            try {
                if (!repeatedCaret(owner, verified, true, -1)) return false;
                String value = draft;
                // Consume the action before crossing the process boundary.
                // Even an exception or a refusal cannot replay a dispatched key.
                Runnable cleanup = redact;
                redact = null;
                consumeDraft();
                checkingPosition = false;
                try {
                    return send.test(owner, value);
                } finally {
                    if (cleanup != null) cleanup.run();
                }
            } finally {
                checkingPosition = false;
            }
        }


        // Losing a previously verified position invalidates the current
        // gesture. Clearing the old coordinates must not make the next key
        // unguarded. Remember only the owner and last known insertion point.
        private void withdraw(int session, InputConnection owner, long notice,
                              long observed, int left, int right) {
            windowOwner = new java.lang.ref.WeakReference<>(owner);
            if (observed >= 0) {
                left = (int) (observed >>> 32);
                right = (int) observed;
            }
            withdrawnCaret = left == right ? left : -1;
            withdrawnSession = unobservedSession = session;
            unobservedNotice = notice;
            waitingView = earlySession = -1;
            warned = false;
            preeditSelection.checkedPosition(false);
        }

        private boolean awaitingEvidence() {
            return unobservedSession == inputSession;
        }

        // An editor can keep our temporary range through hide, restart,
        // password mode and a round trip through another field. Carry only
        // a veto. No text, field names, strong editor handle or edit permission.
        // Bound the tag payload to 1 KiB. Never evict an unresolved selection
        // to start another external operation which could leave one behind.
        private static final int PREFIX_LIMIT = 32;
        private javax.crypto.Mac prefixMac;

        // Per-service, memory-only keyed tags. No key or tag is logged or
        // persisted. Compute only at bulk release and exceptional rebinds.
        private byte[] prefixTag(EntryField field) {
            if (field == null || !field.present) return null;
            try {
                if (prefixMac == null) {
                    javax.crypto.Mac mac = javax.crypto.Mac.getInstance("HmacSHA256");
                    mac.init(javax.crypto.KeyGenerator.getInstance("HmacSHA256").generateKey());
                    prefixMac = mac;
                }
                prefixMac.reset();
                prefixMac.update(java.nio.ByteBuffer.allocate(12).putInt(field.id)
                        .putInt(field.app == null ? -1 : field.app.length())
                        .putInt(field.field == null ? -1 : field.field.length()).array());
                if (field.app != null) prefixMac.update(field.app.getBytes(java.nio.charset.StandardCharsets.UTF_16BE));
                if (field.field != null) prefixMac.update(field.field.getBytes(java.nio.charset.StandardCharsets.UTF_16BE));
                return prefixMac.doFinal();
            } catch (java.security.GeneralSecurityException | RuntimeException unavailable) {
                return null;
            }
        }

        private final class PrefixRisk extends java.lang.ref.WeakReference<InputConnection> {
            final byte[] tag;
            final int end;
            final long origin;

            PrefixRisk(InputConnection owner, byte[] tag, int end, long origin) {
                super(owner);
                this.tag = tag;
                this.end = end;
                this.origin = origin;
            }
        }
        private final java.util.ArrayList<PrefixRisk> pendingPrefixes = new java.util.ArrayList<>();
        private PrefixRisk prefixRisk;
        private long prefixClick = -1;
        private int clickStart = -1, clickEnd = -1;

        private boolean prefixFull() { return pendingPrefixes.size() >= PREFIX_LIMIT; }

        private void afterUncertainPrefix(long session, InputConnection owner, byte[] tag, int end) {
            if (owner == null) return;
            PrefixRisk risk = new PrefixRisk(owner, tag, end, session);
            // Collection of an InputConnection wrapper is not a caret report.
            pendingPrefixes.removeIf(old -> old.get() == owner && java.util.Arrays.equals(old.tag, tag));
            pendingPrefixes.add(risk);
            if (session == inputSession) {
                protectPrefix(risk, owner);
            } else {
                // The system can start another input inside setSelection.
                resumePrefix(inputSession, null, null);
            }
        }

        private void protectPrefix(PrefixRisk risk, InputConnection owner) {
            uncertainPrefixSession = inputSession;
            prefixRisk = risk;
            clearPrefixClick();
            withdraw(inputSession, owner, preeditSelection.noticeRevision(), -1, -1, -1);
        }

        private boolean resumePrefix(int session, EntryField field, InputConnection owner) {
            if (pendingPrefixes.isEmpty() || session != inputSession) return false;
            if (awaitingPrefix() && windowOwner != null && windowOwner.get() != null) return true;
            if (field == null) field = new EntryField(getCurrentInputEditorInfo());
            if (session != inputSession) return false;
            byte[] tag = prefixTag(field);
            PrefixRisk match = null;
            for (PrefixRisk risk : pendingPrefixes) {
                if (tag == null || java.util.Arrays.equals(risk.tag, tag)) match = risk;
            }
            if (match == null) return false;
            // Arm first: even the connection lookup can reenter this service.
            protectPrefix(match, owner);
            if (owner == null) {
                owner = getCurrentInputConnection();
                if (session != inputSession || !awaitingPrefix()) return true;
                windowOwner = new java.lang.ref.WeakReference<>(owner);
            }
            if (tag == null) {
                // Unknown identity must not clear another field's protection.
                prefixRisk = new PrefixRisk(null, null, -1, session);
            } else {
                for (PrefixRisk risk : pendingPrefixes) {
                    if (risk.get() == owner && java.util.Arrays.equals(risk.tag, tag)) prefixRisk = risk;
                }
            }
            return true;
        }

        private void clearPrefixClick() {
            prefixClick = clickStart = clickEnd = -1;
        }

        private void observePrefixSelection(int start, int end, boolean moved, boolean composing) {
            if (prefixClick < 0) return;
            // A stationary notice may name a different selection. It cannot
            // redirect a click, even if a later echo returns to its endpoints.
            if (!awaitingPrefix() || password || composing || holding() || start < 0 || end < 0
                    || (clickStart >= 0 && (moved || start != clickStart || end != clickEnd))) {
                clearPrefixClick();
            } else if (moved) {
                clickStart = start;
                clickEnd = end;
            }
        }

        private boolean clickedAndMoved(int start, int end) {
            return prefixClick >= 0 && prefixClick + 1 == emojiSelectionRevision
                    && start == clickStart && end == clickEnd;
        }

        private boolean differentSelection(int start, int end) {
            // A duplicate report is not a user choice. Require a click in
            // the new session, one movement, and both ordered readbacks.
            if (!clickedAndMoved(start, end) || holding() || prefixRisk.tag == null
                    || start < 0 || end < 0 || start == end) return false;
            for (PrefixRisk risk : pendingPrefixes) {
                if (java.util.Arrays.equals(risk.tag, prefixRisk.tag) && Math.min(start, end) == 0
                        && Math.max(start, end) == risk.end) return false;
            }
            return true;
        }

        private boolean awaitingPrefix() { return uncertainPrefixSession == inputSession; }

        private boolean readyAfterPrefix() {
            if (!awaitingPrefix()) return true;
            InputConnection original = windowOwner == null ? null : windowOwner.get();
            if (original != null && confirmPosition(original)) return true;
            if (awaitingPrefix()) toast("批量删除未确认，请在正文中点选插入位置");
            return false;
        }

        // An unsupported editor can ignore the hints and return a full
        // document. Only validate the numeric bounds; never copy its text.
        private long readExtractedPosition(InputConnection owner) {
            ExtractedTextRequest request = new ExtractedTextRequest();
            request.hintMaxChars = 2;
            request.hintMaxLines = 1;
            try {
                ExtractedText result = owner.getExtractedText(request, 0);
                if (result == null || result.text == null || result.partialStartOffset != -1
                        || result.startOffset < 0 || result.selectionStart < 0
                        || result.selectionEnd < 0) return -1;
                int length = result.text.length();
                long offset = result.startOffset;
                if (result.selectionStart > length || result.selectionEnd > length
                        || offset + length > Integer.MAX_VALUE) return -1;
                return ((offset + result.selectionStart) << 32) | (offset + result.selectionEnd);
            } catch (RuntimeException unavailable) {
                return -1;
            }
        }

        private void rememberPosition(InputConnection owner, long pair, boolean extracted) {
            if (receiptOwner == null || receiptOwner.get() != owner)
                receiptOwner = new java.lang.ref.WeakReference<>(owner);
            receiptSession = inputSession;
            receiptStart = (int) (pair >>> 32);
            receiptEnd = (int) pair;
            receiptNotice = preeditSelection.noticeRevision();
            receiptExtracted = extracted;
        }

        private void accepted(int session, InputConnection owner, int units) {
            if (session != inputSession) return;
            if (session == earlySession) earlySession = -1;
            if (session == receiptSession && receiptOwner.get() == owner) {
                // A host can transform text. The predicted end can veto a
                // different destination, never authorize the next action.
                int prior = Math.min(receiptStart, receiptEnd);
                receiptStart = receiptEnd = prior < 0 || prior > Integer.MAX_VALUE - units
                        ? -1 : prior + units;
                if (session == withdrawnSession) {
                    withdrawnCaret = receiptStart;
                    return;
                }
            }
            if (session == unobservedSession) unobservedSession = -1;
        }

        // Read only the numeric endpoints. Even zero context can return the
        // selected range, so never call this on restricted fields. The
        // block's text is used only to check endpoint bounds and not retained.
        private long readPosition(InputConnection owner) {
            if (Build.VERSION.SDK_INT < 31) return -1;
            try {
                SurroundingText window = owner.getSurroundingText(0, 0, 0);
                if (window == null || window.getOffset() < 0 || window.getText() == null) return -1;
                int left = window.getSelectionStart();
                int right = window.getSelectionEnd();
                int length = window.getText().length();
                long offset = window.getOffset();
                if (left < 0 || right < 0 || left > length || right > length
                        || offset + length > Integer.MAX_VALUE) return -1;
                return ((offset + left) << 32) | (offset + right);
            } catch (RuntimeException unsupported) {
                return -1;
            }
        }

        private boolean liveOwner(int session, EntryField field, InputConnection owner) {
            if (owner == null || !eligible(session, field) || !isInputViewShown()) return false;
            EditorInfo live = getCurrentInputEditorInfo();
            if (!field.matches(live) || VoiceEditChannel.editConnection(live) != null
                    || owner != getCurrentInputConnection()) return false;
            EditorInfo latest = getCurrentInputEditorInfo();
            return field.matches(latest) && eligible(session, field) && isInputViewShown()
                    && VoiceEditChannel.editConnection(latest) == null
                    && owner == getCurrentInputConnection() && eligible(session, field)
                    && !hasVoiceWork() && !hostReportsComposing();
        }

        private void sampleWindow(long ticket, int session, EntryField field, InputConnection owner,
                                  String pending) {
            if (sampledSession == session || checkingPosition || holding() || awaitingPrefix() || ticket != generation
                    || !pending.contentEquals(buffer) || !preeditSelection.canSampleOpening()) return;
            long notice = preeditSelection.noticeRevision();
            long revision = preeditSelection.writeRevision();
            long serial = anchorSerial;
            long composition = preeditSelection.compositionRevision();
            long display = shownGeneration;
            BooleanSupplier current = () -> session == inputSession && ticket == generation
                    && serial == anchorSerial && display == shownGeneration && pending.contentEquals(buffer)
                    && revision == preeditSelection.writeRevision() && notice == preeditSelection.noticeRevision()
                    && composition == preeditSelection.compositionRevision() && preeditSelection.canSampleOpening();
            checkingPosition = true;
            try {
                if (!liveOwner(session, field, owner) || !current.getAsBoolean()) return;
                waitingView = -1;
                sampledSession = unobservedSession = session;
                unobservedNotice = notice;
                warned = false;
                windowOwner = new java.lang.ref.WeakReference<>(owner);
                long pair = readPosition(owner);
                boolean fallback = pair < 0;
                if (fallback) {
                    // This is another editor call. Revalidate the exact owner,
                    // privacy flags and revisions after the first one returns.
                    if (!current.getAsBoolean() || !liveOwner(session, field, owner)
                            || !current.getAsBoolean()) return;
                    pair = readExtractedPosition(owner);
                }
                if (pair < 0 || !current.getAsBoolean() || !liveOwner(session, field, owner)
                        || !current.getAsBoolean()) return;
                extractedWindow = fallback;
                unobservedSession = -1;
                preeditSelection.rememberWindow((int) (pair >>> 32), (int) pair, pending.isEmpty());
            } catch (RuntimeException unavailable) {
                // Fall back to the existing report path without a fabricated origin.
            } finally {
                checkingPosition = false;
            }
        }


        // Only a visible opening with known endpoints, or an ambiguous
        // earlier acknowledgement. Never poll, retain text, or update UI
        // from this read. A different session owns its own state.
        boolean confirmPosition(InputConnection owner) {
            return confirmPosition(owner, null, -1);
        }

        private boolean knownOpening() {
            return preeditSelection.needsReadback() && !preeditSelection.needsWindow()
                    && !preeditSelection.earlierReport();
        }

        // An explicit move resets the hint. The first stationary echo of a
        // known opening also supersedes the early notice ticket. Neither
        // a lone unanchored echo nor a composition end proves an opening.
        void reportedOpening(int session, boolean moved, boolean corroborated, long notice) {
            if (!moved && (!corroborated || earlySession != session || earlyNotice + 1 != notice)) return;
            if (session == receiptSession || awaitingEvidence() || preeditSelection.needsReadback()
                    || !eligible(session, voiceField) || !isInputViewShown()) return;
            preeditSelection.armFirstPosition();
        }

        private boolean confirmPosition(InputConnection owner, EntryField multiline, long gestureNotice) {
            if (checkingPosition || holding()) return false;
            boolean blind = awaitingEvidence();
            int session = inputSession;
            EntryField original = voiceField;
            boolean follow = !blind && !preeditSelection.needsReadback() && session == receiptSession;
            boolean starting = !blind && !follow && !preeditSelection.needsReadback();
            if (starting) {
                if (earlySession != session) return true;
                earlySession = -1;
                EntryField field = multiline == null ? original : multiline;
                if (!eligible(session, field) || !isInputViewShown() || earlyOwner.get() != owner
                        || earlyNotice != preeditSelection.noticeRevision() || earlyAnchor != anchorSerial
                        || earlyRevision != preeditSelection.writeRevision()) return true;
                checkingPosition = true;
                try {
                    // Metadata changes before a fresh gesture retire the old
                    // hint; the gesture's own binding still checks its field.
                    boolean same = field.matches(getCurrentInputEditorInfo());
                    if (session != inputSession || earlyNotice != preeditSelection.noticeRevision()
                            || earlyAnchor != anchorSerial || earlyRevision != preeditSelection.writeRevision())
                        return false;
                    if (!same) return true;
                    preeditSelection.armFirstPosition();
                } finally {
                    checkingPosition = false;
                }
            }
            boolean early = !blind && !follow && !preeditSelection.needsReadback();
            boolean disputed = preeditSelection.earlierReport();
            boolean window = preeditSelection.needsWindow();
            int left = preeditSelection.wantedStart();
            int right = preeditSelection.wantedEnd();
            long serial = anchorSerial;
            long notice = preeditSelection.noticeRevision();
            long stamp = preeditSelection.writeRevision();
            long composition = preeditSelection.compositionRevision();
            long revision = emojiSelectionRevision;
            long display = shownGeneration;
            long ticket = generation;
            BooleanSupplier current = () -> session == inputSession && serial == anchorSerial
                    && ticket == generation && notice == preeditSelection.noticeRevision()
                    && stamp == preeditSelection.writeRevision() && revision == emojiSelectionRevision
                    && composition == preeditSelection.compositionRevision() && display == shownGeneration
                    && left == preeditSelection.wantedStart() && right == preeditSelection.wantedEnd()
                    && disputed == preeditSelection.earlierReport() && blind == awaitingEvidence()
                    && original == voiceField && (blind || early || follow || preeditSelection.needsReadback());
            checkingPosition = true;
            try {
                EntryField field = multiline == null ? original : multiline;
                if (preeditSelection.publishing()) return false;
                if (!liveOwner(session, field, owner) || !current.getAsBoolean()
                        || (window && (windowOwner == null || windowOwner.get() != owner))) {
                    // Keep the original check armed for a fresh gesture. A
                    // restricted or local field never took part in window
                    // observation. Retire its disputed echo without reading.
                    if (!blind && !early && current.getAsBoolean() && !eligible(session, field))
                        preeditSelection.checkedPosition(false);
                    return false;
                }
                if (blind) {
                    if (windowOwner == null || windowOwner.get() != owner) return false;
                    // A stationary notification, even a repeated one, predates
                    // this action. Confirm the actual caret before the first
                    // write and after any loss of the position channel.
                    if (withdrawnSession == session || notice > unobservedNotice) {
                        boolean reported = notice > unobservedNotice;
                        BooleanSupplier verified = () -> current.getAsBoolean() && liveOwner(session, field, owner)
                                && current.getAsBoolean();
                        // On reopening, an ordered anchor may precede the
                        // monitor. A stationary echo plus two fresh, exact
                        // readbacks can confirm that original selection.
                        if (reported && waitingView == session && withdrawnSession != session
                                && preeditSelection.corroboratedOpeningSince(unobservedNotice)) {
                            return repeatedPosition(owner, verified, true, left, right);
                        }
                        if (reported && awaitingPrefix() && differentSelection(left, right)
                                && (gestureNotice < 0 || gestureNotice == notice)) {
                            return repeatedPosition(owner, verified, true, left, right);
                        }
                        if (reported && (left < 0 || left != right
                                || (gestureNotice >= 0 && gestureNotice != notice))) return false;
                        return repeatedCaret(owner, verified, true, reported ? left : withdrawnCaret);
                    }
                    // While the monitor is queued, either position channel
                    // may already work. Never replace a selection this way.
                    if (waitingView == session) {
                        waitingView = -1;
                        BooleanSupplier verified = () -> current.getAsBoolean() && liveOwner(session, field, owner)
                                && current.getAsBoolean();
                        if (repeatedCaret(owner, verified, true, -1)) return true;
                        if (!verified.getAsBoolean()) return false;
                    }
                    if (!warned) {
                        warned = true;
                        toast("未能确认光标位置，请先在正文中点选输入位置");
                    }
                    return false;
                }
                if (early) {
                    // Before a view subscription, a missing initial position
                    // can never authorize replacing text. Two observations
                    // must agree on a single insertion point.
                    BooleanSupplier verified = () -> current.getAsBoolean() && liveOwner(session, field, owner)
                            && current.getAsBoolean();
                    if (repeatedCaret(owner, verified, true, -1)) return true;
                    if (verified.getAsBoolean()) {
                        windowOwner = new java.lang.ref.WeakReference<>(owner);
                        unobservedSession = session;
                        unobservedNotice = notice;
                        warned = false;
                    }
                    return false;
                }
                // A successful key is not a standing permission to replace
                // a later selection. Recheck one short receipt on this action.
                if (follow && receiptOwner.get() != owner) return false;
                int expectedStart = follow && notice == receiptNotice ? receiptStart : left;
                int expectedEnd = follow && notice == receiptNotice ? receiptEnd : right;
                long pair;
                boolean viaExtraction = follow ? receiptExtracted : window && extractedWindow;
                if ((starting || knownOpening() || (follow && !receiptExtracted)) && Build.VERSION.SDK_INT >= 31) {
                    pair = readPosition(owner);
                    if (pair < 0) {
                        if (!current.getAsBoolean() || !liveOwner(session, field, owner)
                                || !current.getAsBoolean()) return false;
                        pair = readExtractedPosition(owner);
                        viaExtraction = true;
                    }
                } else {
                    pair = window && !extractedWindow ? readPosition(owner) : readExtractedPosition(owner);
                }
                boolean matches = pair >= 0 && (int) (pair >>> 32) == expectedStart && (int) pair == expectedEnd;
                if (!current.getAsBoolean() || !liveOwner(session, field, owner)
                        || !current.getAsBoolean()) return false;
                if (matches) {
                    rememberPosition(owner, pair, viaExtraction);
                    if (!follow) preeditSelection.checkedPosition(true);
                } else withdraw(session, owner, notice, pair, expectedStart, expectedEnd);
                return matches;
            } catch (RuntimeException changed) {
                return false;
            } finally {
                checkingPosition = false;
            }
        }

        private Request active;
        private long generation;

        private boolean eligible(int session, EntryField field) {
            return session == inputSession && session == positionSession && !password
                    && localEditConnectionId == null && field != null && field.present
                    && field.type != 0 && !passwordType(field.type)
                    && (field.options & EditorInfo.IME_FLAG_NO_PERSONALIZED_LEARNING) == 0;
        }

        int mode(InputConnection owner) {
            Request r = active;
            return r != null && r.owner == owner && r.accepted && eligible(r.session, r.field)
                    ? InputConnection.CURSOR_UPDATE_IMMEDIATE | InputConnection.CURSOR_UPDATE_MONITOR
                    : InputConnection.CURSOR_UPDATE_IMMEDIATE;
        }

        private void release(Request r) {
            if (Build.VERSION.SDK_INT < 33 || r == null || !r.accepted
                    || (active != null && active.owner == r.owner)) return;
            r.accepted = false;
            try {
                r.owner.requestCursorUpdates(0, 0);
            } catch (RuntimeException unavailable) {
                // The original connection may already be closed.
            }
        }

        void stop() {
            if (repeats != null && repeats.session != inputSession) repeats = null;
            clearPrefixClick();
            discardDraft();
            ++generation;
            Request previous = active;
            active = null;
            release(previous);
        }

        void observeField(EditorInfo live) {
            if (!holding() && awaitingPrefix()) {
                clearPrefixClick();
                prefixClick = prefixRisk.origin != inputSession && eligible(inputSession, voiceField)
                        && voiceField.matches(live) ? emojiSelectionRevision : -1;
            }
            if (holding() && (voiceField == null || !voiceField.matches(live) || windowOwner == null
                    || windowOwner.get() != getCurrentInputConnection()
                    || VoiceEditChannel.editConnection(live) != null)) {
                discardDraft();
                refresh();
            }
            if (active != null && (!active.field.matches(live)
                    || VoiceEditChannel.editConnection(live) != null)) stop();
        }

        void offer(int session, EntryField field) {
            if (session != inputSession) return;
            if (awaitingPrefix() && windowOwner != null && windowOwner.get() == null) {
                resumePrefix(session, field, null);
                if (session != inputSession) return;
            }
            if (!eligible(session, field)) {
                stop();
                return;
            }
            long ticket = ++generation;
            // A hidden view can reopen without onStartInput. Keep the gap
            // before the deferred observer from becoming a blind first write.
            if (earlySession != session && active == null && sampledSession != session
                    && preeditSelection.needsOpeningPosition() && !awaitingEvidence()
                    && isInputViewShown()) {
                InputConnection owner = getCurrentInputConnection();
                if (ticket != generation || session != inputSession) return;
                windowOwner = new java.lang.ref.WeakReference<>(owner);
                waitingView = unobservedSession = session;
                unobservedNotice = preeditSelection.noticeRevision();
                warned = false;
            } else if (earlySession != session && receiptSession != session && active == null
                    && !awaitingEvidence() && !preeditSelection.needsReadback() && isInputViewShown()) {
                // onStartInput may have run with a hidden keyboard. A known
                // EditorInfo position is still only a hint. Arm its check now,
                // before the deferred monitor and on pre-33 devices without one.
                preeditSelection.armFirstPosition();
            }
            keyHandler.post(() -> start(ticket, session, field));
        }

        private void start(long ticket, int session, EntryField field) {
            if (ticket != generation || !eligible(session, field)) return;
            Request opening = null;
            boolean armed = false;
            boolean verified = false;
            try {
                if (!isInputViewShown() || ticket != generation) return;
                InputConnection owner = getCurrentInputConnection();
                EditorInfo current = getCurrentInputEditorInfo();
                if (ticket != generation || !eligible(session, field)) return;
                if (owner == null || !field.matches(current) || VoiceEditChannel.editConnection(current) != null) {
                    stop();
                    return;
                }
                if (active != null) {
                    if (active.session == session && active.owner == owner && active.field.matches(current)) return;
                    stop();
                    return;
                }
                if (hasVoiceWork() || owner != getCurrentInputConnection()
                        || !field.matches(getCurrentInputEditorInfo()) || !isInputViewShown()
                        || ticket != generation || !eligible(session, field)) return;
                if (Build.VERSION.SDK_INT < 33) {
                    sampleWindow(ticket, session, field, owner, "");
                    return;
                }
                opening = new Request(session, field, owner);
                active = opening;
                earlySession = -1;
                preeditSelection.armFirstPosition();
                armed = buffer.length() == 0 && preeditSelection.needsOpeningPosition();
                if (armed) preeditSelection.requestOpeningPosition();
                opening.accepted = owner.requestCursorUpdates(
                        InputConnection.CURSOR_UPDATE_IMMEDIATE | InputConnection.CURSOR_UPDATE_MONITOR,
                        InputConnection.CURSOR_UPDATE_FILTER_INSERTION_MARKER);
                // A synchronous callback may replace the owner or make the
                // field private without a new onStartInput notification.
                if (opening.accepted && active == opening && session == inputSession) {
                    EditorInfo after = getCurrentInputEditorInfo();
                    verified = field.matches(after) && VoiceEditChannel.editConnection(after) == null
                            && owner == getCurrentInputConnection() && isInputViewShown()
                            && field.matches(getCurrentInputEditorInfo());
                }
            } catch (RuntimeException unavailable) {
                // Unsupported editors keep the existing selection fallback.
            } finally {
                if (opening != null) {
                    if (active != opening) release(opening);
                    else if (!verified || !eligible(session, field)) {
                        if (armed && session == inputSession) preeditSelection.forgetOpening();
                        active = null;
                        release(opening);
                    }
                    sampleWindow(ticket, session, field, opening.owner, "");
                }
            }
        }
    }

    // One-shot bootstrap is independent of the visible-view subscription.
    private void requestOpeningPosition(int session, EntryField opening) {
        if (android.os.Build.VERSION.SDK_INT < 33 || !preeditSelection.needsOpeningPosition()
                || !opening.present || opening.type == 0 || password || buffer.length() != 0) return;
        try {
            if (privateInput() || session != inputSession) return;
            InputConnection owner = getCurrentInputConnection();
            if (owner == null || session != inputSession || !opening.matches(getCurrentInputEditorInfo())
                    || owner != getCurrentInputConnection() || session != inputSession
                    || !opening.matches(getCurrentInputEditorInfo()) || session != inputSession
                    || password || hasVoiceWork() || hostReportsComposing() || buffer.length() != 0
                    || !preeditSelection.needsOpeningPosition()) return;
            preeditSelection.requestOpeningPosition();
            boolean accepted = owner.requestCursorUpdates(InputConnection.CURSOR_UPDATE_IMMEDIATE,
                    InputConnection.CURSOR_UPDATE_FILTER_INSERTION_MARKER);
            if (session == inputSession && !accepted) preeditSelection.forgetOpening();
        } catch (RuntimeException unsupported) {
            if (session == inputSession) preeditSelection.forgetOpening();
        }
    }
    // Our pending text lives in the IME. The platform defaults finish the
    // current connection's composition, which may already belong to a new field.
    @Override public void onFinishInput(){inputSession++;editorActions.reset();
        keyHandler.removeCallbacksAndMessages(null);
        retireInputTarget();
    }

    // A client can be detached while the same keyboard view is still alive.
    // Invalidate its actions before entering callbacks that can run them.
    @Override public void onUnbindInput() {
        inputSession++;
        editorActions.reset();
        retireInputTarget();
        super.onUnbindInput();
    }

    @Override public void onBindInput() {
        inputSession++;
        editorActions.reset();
        retireInputTarget();
        super.onBindInput();
    }

    @Override public void onFinishInputView(boolean finishingInput) {
        inputSession++;
        editorActions.reset();
        retireInputTarget();
    }

    @Override public void onFinishCandidatesView(boolean finishingInput) {
        inputSession++;
        editorActions.reset();
        retireInputTarget();
    }

    @SuppressWarnings("deprecation")
    @Override public void onViewClicked(boolean focusChanged) {
        // A known focus change retires the old session before any lookup
        // can deliver a queued action on the reused connection.
        if (focusChanged) {
            resetFocusedInput(null);
            return;
        }
        // A click alone does not invalidate local composition. Capture
        // its origin before either getter can start a different preedit.
        int session = inputSession;
        long epoch = voiceEditEpoch, revision = voiceReviewRevision;
        EntryField pending = preeditField;
        CursorWatch.RepeatField held = cursorWatch.repeats;
        BooleanSupplier previous = editorActions.observedTarget();
        EditorInfo live = getCurrentInputEditorInfo();
        if (session != inputSession) return;
        if (pending == null && held != null) cursorWatch.observeRepeat(held, live);
        if (session != inputSession) return;
        if (!password && live != null && passwordType(live.inputType)) {
            resetFocusedInput(live);
        } else if (!password) {
            if (cursorWatch.retireChangedPreedit(pending, live, null)) return;
            cursorWatch.observeField(live);
            if (session != inputSession) return;
            // A click may be the only sign of a temporary change of field.
            editorActions.observeTarget(previous, live);
            if (session == inputSession && epoch == voiceEditEpoch && revision == voiceReviewRevision) {
                observeVoiceSelection(true, live);
            }
            editorActions.verifyTarget(previous, session != inputSession || epoch != voiceEditEpoch);
        }
    }

    // Metadata can change without a lifecycle notification. Retire local
    // preedit before a hardware key is routed or a new button is bound.
    private boolean adoptPasswordSurface() {
        if (password) return false;
        int session = inputSession;
        EntryField pending = preeditField;
        EditorInfo live = getCurrentInputEditorInfo();
        if (session != inputSession) return true;
        if (cursorWatch.retireChangedPreedit(pending, live, null)) return true;
        if (live == null) return false;
        if (!passwordType(live.inputType)) {
            // A freshly visible control may precede both show callbacks.
            // Old controls fail the session test before reaching this point.
            if (hiddenPositionSession == session && isInputViewShown()) {
                restorePositionBinding(session, live);
                if (session != inputSession) return true;
            }
            return false;
        }
        resetFocusedInput(live);
        return true;
    }

    private void resetFocusedInput(EditorInfo live) {
        int session = ++inputSession;
        if (live == null) {
            live = getCurrentInputEditorInfo();
            if (session != inputSession) return;
        }
        protectInputType(live);
        editing = false;
        phrasesOpen = false;
        editorActions.reset();
        retireInputTarget();
        if (inputSession != session || !isInputViewShown()) return;
        restorePositionBinding(session, live);
        if (inputSession == session) rebindInputSurface(session);
    }

    // The framework can update live metadata inside the view callback.
    // Return the session we expected, not one started by a nested callback.
    private int refreshInputProtection(EditorInfo hint) {
        int opening = inputSession;
        long epoch = voiceEditEpoch, revision = voiceReviewRevision;
        boolean wasPassword = password;
        BooleanSupplier previous = editorActions.observedTarget();
        protectInputType(hint);
        EditorInfo live = getCurrentInputEditorInfo();
        if (inputSession != opening) return opening;
        protectInputType(live);
        if (!password) {
            editorActions.observeTarget(previous, live);
            if (opening == inputSession && epoch == voiceEditEpoch && revision == voiceReviewRevision) {
                // Metadata can change before or inside onStartInputView while
                // the view and the framework's original hint stay the same.
                observeVoiceSelection(true, live);
            }
            editorActions.verifyTarget(previous, opening != inputSession || epoch != voiceEditEpoch);
            return opening;
        }
        if (wasPassword || keySurfaceSession != inputSession) return opening;
        int session = ++inputSession;
        editorActions.reset();
        retireInputTarget();
        return session;
    }

    @Override public void onStartInputView(EditorInfo info, boolean restarting) {
        // A re-created surface must not inherit an unconfirmed direct key.
        cursorWatch.discardDraft();
        // The incoming hint may be the only sign of a switch. Live metadata
        // can still describe the old field throughout this callback.
        int session = inputSession;
        EntryField previous = preeditField != null ? preeditField : keySurfaceField;
        boolean changedLink = positionSession == session && !password
                && !java.util.Objects.equals(localEditConnectionId, VoiceEditChannel.editConnection(info));
        if (changedLink || (keySurfaceSession == session && previous != null && !previous.matches(info))) {
            session = ++inputSession;
            protectInputType(info);
            editorActions.reset();
            retireInputTarget();
            if (inputSession != session) return;
        } else if (voiceField != null && (!voiceField.matches(info)
                || !java.util.Objects.equals(voiceConnectionId, VoiceEditChannel.connection(info)))) {
            // A rebuild may already have bound the new keys. Check the
            // recording's own field and channel independently.
            observeVoiceSelection(true, info);
            if (inputSession != session) return;
        }
        session = refreshInputProtection(info);
        if (inputSession != session) return;
        super.onStartInputView(info, restarting);
        if (inputSession != session) return;
        session = refreshInputProtection(info);
        if (inputSession != session) return;
        // A transition can keep the window open and reuse the same view.
        restorePositionBinding(session, info);
        if (inputSession != session) return;
        if (keySurfaceSession != session) rebindInputSurface(session);
        if (inputSession == session) syncClipboard();
        if (inputSession == session) cursorWatch.offer(session, new EntryField(info));
    }

    // A hidden view can return without a new onStartInput. Restore the
    // local field clock once. Initial endpoints from the old view are stale.
    private void restorePositionBinding(int session, EditorInfo hint) {
        if (session != inputSession || positionSession == session) return;
        if (password) {
            cursorWatch.resumePrefix(session, hint == null ? null : new EntryField(hint), null);
            return;
        }
        // Even an inconclusive view hint consumes the fallback. Do not
        // let a later key retry the binding without that evidence.
        hiddenPositionSession = -1;
        InputConnection owner = getCurrentInputConnection();
        if (owner == null || session != inputSession || positionSession == session) return;
        EditorInfo info = getCurrentInputEditorInfo();
        if (info == null || session != inputSession || positionSession == session) return;
        EntryField field = new EntryField(info);
        String local = VoiceEditChannel.editConnection(info);
        if (hint != null && (!field.matches(hint)
                || !java.util.Objects.equals(local, VoiceEditChannel.editConnection(hint)))) return;
        if (passwordType(field.type) || owner != getCurrentInputConnection()
                || session != inputSession || positionSession == session) return;
        EditorInfo latest = getCurrentInputEditorInfo();
        if (!field.matches(latest) || !java.util.Objects.equals(local, VoiceEditChannel.editConnection(latest))
                || session != inputSession || positionSession == session || password) return;
        bindPosition(session, info, local);
        if (cursorWatch.resumePrefix(session, field, owner)) return;
        if (local == null) requestOpeningPosition(session, field);
    }

    private void rebindInputSurface(int session) {
        if (getCurrentInputConnection() == null || inputSession != session) return;
        if (voiceHold != null) voiceHold.bindInputSession(session);
        if (session != inputSession) return;
        if (backspaceGesture != null) backspaceGesture.bind(session);
        if (session == inputSession) rebuild();
    }

    private void retireInputTarget() {
        int session = inputSession;
        discardPreedit();
        current = new String[0];
        localEditConnectionId = null;
        typingConnectionId = null;
        preeditSelection.watchField(null);
        preeditSelection.reset(-1, -1);
        clearEmojiSearch();
        emojiScrollMemory.reset(inputSession);
        if (phraseAssociation != null) phraseAssociation.clear();
        if (mathAssociation != null) mathAssociation.clear();
        LearningStore.cancelPendingAutomatic();
        stopClipboard();
        if (session != inputSession) return;
        if (personalPanel != null) personalPanel.resetSplit();
        if (backspaceGesture != null) backspaceGesture.unbind();
        if (session != inputSession) return;
        if (beforeCaret != null) beforeCaret.invalidate();
        if (voiceHold != null) voiceHold.clearInputSession();
        // Stopping a hold may rebuild the view and open another editor.
        if (session == inputSession) cancelVoice();
        if (session == inputSession) cursorWatch.stop();
    }
    @Override public void onWindowShown(){
        super.onWindowShown();
        int session = refreshInputProtection(null);
        if (inputSession != session) return;
        restorePositionBinding(session, null);
        if (inputSession != session) return;
        loadVoiceHoldSettings();
        clearCandidatePages();
        if(voiceHold!=null&&getCurrentInputConnection()!=null)voiceHold.bindInputSession(inputSession);
        if(backspaceGesture!=null&&getCurrentInputConnection()!=null)backspaceGesture.bind(inputSession);
        // A reused input view must not keep the key targets of the hidden session.
        if (keySurfaceSession != inputSession || emojiPanelActive()) rebuild();
        else refresh();
        KeyTarget opening = new KeyTarget();
        keyHandler.post(() -> {
            if (!opening.current()) return;
            showLearningNotice();
            if (!opening.current()) return;
            syncClipboard();
            if (!opening.current()) return;
            captureClipboard(false);
            if (opening.current() && mathAssociation != null) mathAssociation.request();
            if (opening.current() && phraseAssociation != null) phraseAssociation.request();
        });
        if(getWindow()!=null)ThemeBars.navigation(this,getWindow().getWindow());
        if (inputSession == session) cursorWatch.offer(session, keySurfaceField);
    }
    @Override public void onWindowHidden(){
        hiddenPositionSession = ++inputSession;
        editorActions.reset();
        retireInputTarget();
        super.onWindowHidden();
    }
    @Override public void onTrimMemory(int level){super.onTrimMemory(level);if(level>=android.content.ComponentCallbacks2.TRIM_MEMORY_RUNNING_LOW)OfflineVoice.trimMemory();}
    @Override public void onDestroy(){inputSession++;clearEmojiSearch();discardPreedit();preeditSelection.reset(-1,-1);editorActions.reset();if(phraseAssociation!=null)phraseAssociation.close();learningOwnerDestroyed=true;LearningStore.cancelPendingAutomatic();if(mathAssociation!=null)mathAssociation.close();stopClipboard();getSharedPreferences("clipboard",0).unregisterOnSharedPreferenceChangeListener(clipboardPreferences);if(voiceHold!=null)voiceHold.clearInputSession();if(backspaceGesture!=null)backspaceGesture.unbind();if(beforeCaret!=null)beforeCaret.invalidate();OfflineVoice.trimMemory();keyHandler.removeCallbacksAndMessages(null);cancelVoice();cursorWatch.stop();super.onDestroy();}
    private LinearLayout column(){LinearLayout l=new LinearLayout(this);l.setOrientation(LinearLayout.VERTICAL);return l;}
    private LinearLayout row(){LinearLayout l=new LinearLayout(this);l.setGravity(Gravity.CENTER);return l;}
    private boolean mathAssociationsEnabled(){try{return getSharedPreferences("associations",0).getBoolean("math",true);}catch(ClassCastException invalid){return false;}}
    private void createMathAssociation(){mathAssociation=new MathAssociation(new MathAssociation.Host(){
        public boolean allowed(){return phraseEditorAllowed()&&!hostReportsComposing()&&buffer.length()==0&&!phrasesOpen&&!emojiPanelActive()&&!hasVoiceWork()&&isInputViewShown()&&mathAssociationsEnabled()&&(backspaceGesture==null||backspaceGesture.phase()==BackspaceGesture.Phase.IDLE)&&(voiceHold==null||voiceHold.state().phase==VoiceHoldController.Phase.IDLE);}
        public int session(){return inputSession;}
        public InputConnection connection(){return getCurrentInputConnection();}
        public SplitSelection.Snapshot read(InputConnection owner){return connectionSnapshot(owner,true);}
        public void show(MathAssociation.Display display){showMathSuggestion(display);}
        public boolean insert(InputConnection owner,int session,SplitSelection.Snapshot expected,
                              BooleanSupplier current,String value){
            return writeDisplayedAction(owner,session,expected,current,value,0);
        }
        public void unavailable(){toast("候选已过期或编辑器未确认，请核对当前位置；未自动重试");}
    });}
    private void showMathSuggestion(MathAssociation.Display display){
        if(mathSuggestionBar==null)return;mathSuggestionBar.removeAllViews();
        if(display==null||buffer.length()>0||privateInput()||phrasesOpen){mathSuggestionBar.setVisibility(View.GONE);return;}
        Button value=button(display.candidate.label+" · "+display.candidate.text,()->mathAssociation.accept(display));value.setPadding(dp(12),0,dp(12),0);value.setMinWidth(dp(120));value.setContentDescription("数学联想 "+display.candidate.label+" "+display.candidate.text);value.setTooltipText(display.candidate.text);HorizontalScrollView scroll=new HorizontalScrollView(this);scroll.addView(value,new ViewGroup.LayoutParams(-2,dp(keyHeight())));mathSuggestionBar.addView(scroll,new LinearLayout.LayoutParams(-1,dp(keyHeight())));mathSuggestionBar.setVisibility(View.VISIBLE);
    }
    private boolean phraseEditorAllowed(){
        EditorInfo info=getCurrentInputEditorInfo();
        if(info==null||(info.inputType&InputType.TYPE_MASK_CLASS)!=InputType.TYPE_CLASS_TEXT||privateInput())return false;
        int variation=info.inputType&InputType.TYPE_MASK_VARIATION;
        return variation!=InputType.TYPE_TEXT_VARIATION_URI&&variation!=InputType.TYPE_TEXT_VARIATION_EMAIL_ADDRESS&&variation!=InputType.TYPE_TEXT_VARIATION_WEB_EMAIL_ADDRESS;
    }
    private boolean phraseAssociationsEnabled(){try{return getSharedPreferences("associations",0).getBoolean(english?"phraseEnglish":"phraseChinese",false);}catch(ClassCastException invalid){return false;}}
    private boolean builtinPredictionsEnabled(){try{return getSharedPreferences("associations",0).getBoolean("builtinPredictions",false);}catch(ClassCastException invalid){return false;}}
    private boolean numericPredictionsEnabled(){try{return getSharedPreferences("associations",0).getBoolean("numericPredictions",false);}catch(ClassCastException invalid){return false;}}
    private void createPhraseAssociation(){phraseAssociation=new PersonalPhraseAssociation(new PersonalPhraseAssociation.Host(){
        public boolean allowed(){return phraseEditorAllowed()&&!hostReportsComposing()&&!math&&!editing&&buffer.length()==0&&!phrasesOpen&&!emojiPanelActive()&&!hasVoiceWork()&&isInputViewShown()&&(savedEnabled()||localEnabled())&&(backspaceGesture==null||backspaceGesture.phase()==BackspaceGesture.Phase.IDLE)&&(voiceHold==null||voiceHold.state().phase==VoiceHoldController.Phase.IDLE);}
        public int session(){return inputSession;}public InputConnection connection(){return getCurrentInputConnection();}
        public PersonalPhraseSuggestions.Language language(){return english?PersonalPhraseSuggestions.Language.ENGLISH:PersonalPhraseSuggestions.Language.CHINESE;}
        public SplitSelection.Snapshot read(InputConnection owner){return connectionSnapshot(owner,true);}
        public PersonalPhraseAssociation.PhraseData phrases()throws Exception{return PersonalStore.get(WangshuIme.this).associationPhrases();}
        public boolean savedEnabled(){return (!numbers||numericPredictionsEnabled())&&phraseAssociationsEnabled();}
        public boolean localEnabled(){return (numbers?numericPredictionsEnabled():builtinPredictionsEnabled())&&DataFiles.ready&&!LearningStore.paused();}
        public boolean enhancementEnabled(){return BuildConfig.NEXT_WORD_MODEL;}
        public List<PersonalPhraseAssociation.Choice> enhanceLocalSuggestions(String before,String after,
                List<PersonalPhraseAssociation.Choice> base,
                PersonalPhraseAssociation.EnhancementCancellation cancellation) {
            if(!BuildConfig.NEXT_WORD_MODEL)return Collections.emptyList();
            String[] input=new String[2*base.size()];
            for(int i=0;i<base.size();i++){
                input[2*i]=base.get(i).suffix;
                input[2*i+1]=base.get(i).label;
            }
            long run=NativeBridge.createPredictionCancellation();
            if(run==0)return Collections.emptyList();
            try{
                if(!cancellation.bind(()->NativeBridge.cancelPrediction(run)))return Collections.emptyList();
                String[] rows=NativeBridge.enhanceChineseNextWords(getAssets(),before,after,input,run);
                if(rows==null)return Collections.emptyList();
                List<PersonalPhraseAssociation.Choice> values=new ArrayList<>();
                for(int i=0;i+1<rows.length;i+=2)values.add(new PersonalPhraseAssociation.Choice(rows[i],rows[i+1],true));
                return values;
            }finally{
                // Unbinding waits for a concurrent cancel signal before releasing the handle.
                cancellation.unbind();
                NativeBridge.destroyPredictionCancellation(run);
            }
        }
        public boolean numericPanel(){return numbers;}
        public boolean cursorEnabled(){
            try{return getSharedPreferences("associations",0).getBoolean("cursorPredictions",true);}
            catch(ClassCastException invalid){return false;}
        }
        public List<PersonalPhraseAssociation.Choice> localSuggestions(String before,String after,
                PersonalPhraseSuggestions.Language language,boolean numericPanel){
            boolean useEnglish=language==PersonalPhraseSuggestions.Language.ENGLISH;
            String[] rows=numericPanel?NativeBridge.predictInNumbers(before,after,useEnglish):NativeBridge.predict(before,after,useEnglish);
            List<PersonalPhraseAssociation.Choice> values=new ArrayList<>();
            for(int i=0;i+1<rows.length;i+=2)values.add(new PersonalPhraseAssociation.Choice(rows[i],rows[i+1],true));
            return values;
        }
        public boolean retract(InputConnection owner,int session,SplitSelection.Snapshot expected,
                               BooleanSupplier current,int units){
            return writeDisplayedAction(owner,session,expected,current,"",units);
        }
        public long revision(){try{return PersonalStore.get(WangshuIme.this).phraseRevision();}catch(java.io.IOException unavailable){return -1;}}
        public void show(PersonalPhraseAssociation.Display display){showPhraseSuggestion(display);}
        public boolean insert(InputConnection owner,int session,SplitSelection.Snapshot expected,
                              BooleanSupplier current,String value){
            return writeDisplayedAction(owner,session,expected,current,value,0);
        }
        public void unavailable(){toast("续写已过期或编辑器未确认，请核对；未自动重试");}
    });}
    private void showPhraseSuggestion(PersonalPhraseAssociation.Display display) {
        if (phraseSuggestionBar == null) return;
        phraseSuggestionBar.removeAllViews();
        Runnable undo = phraseAssociation == null ? null : phraseAssociation.undoAction();
        if ((display == null && undo == null) || buffer.length() > 0 || privateInput() || phrasesOpen) {
            phraseSuggestionBar.setVisibility(View.GONE);
            return;
        }
        int height = dp(keyHeight());
        LinearLayout values = row();
        if (undo != null) {
            Button retract = button("撤销续写", undo);
            retract.setPadding(dp(8), 0, dp(8), 0);
            retract.setContentDescription("仅撤销当前输入位置未被修改的本次续写");
            values.addView(retract, new LinearLayout.LayoutParams(-2, height));
        }
        if (display != null) {
            for (PersonalPhraseAssociation.Choice choice : display.choices) {
                // The exact insertion comes first. Keep the source visible but secondary.
                Button value = button("", () -> phraseAssociation.accept(display, choice));
                android.text.SpannableString title =
                        new android.text.SpannableString(choice.suffix + " · " + choice.label);
                title.setSpan(new android.text.style.RelativeSizeSpan(0.8f), choice.suffix.length(),
                        title.length(), android.text.Spanned.SPAN_EXCLUSIVE_EXCLUSIVE);
                value.setText(title);
                value.setPadding(dp(10), 0, dp(10), 0);
                value.setMinWidth(dp(72));
                value.setContentDescription(choice.label + " " + choice.suffix);
                values.addView(value, new LinearLayout.LayoutParams(-2, height));
            }
        }
        HorizontalScrollView scroll = new HorizontalScrollView(this) {
            @Override public boolean dispatchTouchEvent(MotionEvent event) {
                // Freeze this row before a child handles the down, including a drag.
                if (event.getActionMasked() == MotionEvent.ACTION_DOWN && phraseAssociation != null) {
                    phraseAssociation.beginInteraction(display);
                }
                return super.dispatchTouchEvent(event);
            }
        };
        scroll.addView(values, new ViewGroup.LayoutParams(-2, height));
        phraseSuggestionBar.addView(scroll, new LinearLayout.LayoutParams(-1, height));
        phraseSuggestionBar.setVisibility(View.VISIBLE);
    }
    // A browser may reuse a connection and keep the same selection across fields.
    // Capture immutable metadata at the start, never a mutable EditorInfo reference.
    BooleanSupplier editorFieldGuard() {
        int session = inputSession;
        EditorInfo observed = getCurrentInputEditorInfo();
        EntryField field = new EntryField(observed);
        String local = localEditConnectionId;
        String direct = typingConnectionId;
        // NO_PERSONALIZED_LEARNING disables storage and suggestions. It does
        // not turn an ordinary editor into an opaque password field.
        boolean secret = password || passwordType(field.type);
        return new EditorActions.FieldGuard() {
            @Override public boolean passwordField() { return secret; }
            @Override public boolean noLearning() {
                return (field.options & EditorInfo.IME_FLAG_NO_PERSONALIZED_LEARNING) != 0;
            }
            @Override public int deleteKey(boolean forward) {
                return forward ? KeyEvent.KEYCODE_FORWARD_DEL : KeyEvent.KEYCODE_DEL;
            }

            @Override public BooleanSupplier unchanged() {
                return VoiceEditChannel.unchangedField(direct);
            }

            @Override public EditorActions.LocalWrite captureWrite() {
                return direct == null ? null : VoiceEditChannel.capture(direct)::replace;
            }
            @Override public boolean acceptsKey(InputConnection connection) {
                KeyTarget key = activeKeyTarget;
                return key == null || key.matches(connection);
            }
            @Override public boolean matches(EditorInfo observed) {
                return field.present && session == inputSession && (password || positionSession == session)
                        && secret == (password || passwordType(field.type)) && field.matches(observed)
                        && java.util.Objects.equals(local, localEditConnectionId)
                        && (voiceConnectionId == null || voiceConnectionId.equals(local))
                        && java.util.Objects.equals(local, VoiceEditChannel.editConnection(observed));
            }

            @Override public boolean getAsBoolean() {
                return session == inputSession && matches(getCurrentInputEditorInfo());
            }
        };
    }

    private void createBackspace(){
        beforeCaret = new BeforeCaretEditor(() -> new BeforeCaretEditor.InputSession(
                getCurrentInputConnection(), inputSession, privateInput() || buffer.length() > 0
                        || hostReportsComposing() || preeditSelection.voiceComposition(inputSession),
                editorActions.captureTarget()));
        backspaceGesture=new BackspaceGesture(new BackspaceGesture.Host(){
            private Runnable draftPress;
            @Override public BooleanSupplier captureTarget() {
                draftPress = cursorWatch.captureDraftDelete();
                return editorActions.captureTarget();
            }
            @Override public java.util.function.Supplier<BackspaceGesture.DeleteResult> captureFirstDelete(
                    long session, BooleanSupplier target) {
                Runnable local = draftPress;
                draftPress = null;
                if (local != null) return () -> {
                    local.run();
                    // Nothing in the editor was deleted. Never arm repeat or bulk.
                    return new BackspaceGesture.DeleteResult(false, false);
                };
                String pending = buffer.toString();
                if (pending.isEmpty() && !cursorWatch.readyAfterPrefix()) return null;
                EntryField initial = preeditField;
                long position = emojiSelectionRevision;
                // No-learning fields permit a short-lived equality check for this
                // gesture. Never inspect passwords, unidentified fields or preedit.
                EditorInfo info = pending.isEmpty() ? getCurrentInputEditorInfo() : null;
                if (pending.isEmpty() && info == null) return null;
                boolean readDocument = pending.isEmpty() && !password && !passwordType(info.inputType);
                if (!pending.isEmpty() && initial != null && !initial.matches(getCurrentInputEditorInfo())) {
                    return null;
                }
                EditorActions.Press press = editorActions.capturePress(target, readDocument,
                        () -> session == inputSession && !password && buffer.length() == 0,
                        preeditSelection::insertionOrigins);
                if (press == null) return null;
                return () -> {
                    if (session != inputSession || !pending.contentEquals(buffer)
                            || (!pending.isEmpty() && initial != preeditField)
                            || (!readDocument && position != emojiSelectionRevision)) {
                        return new BackspaceGesture.DeleteResult(false, false);
                    }
                    return backspaceStep(press);
                };
            }
            @Override public BackspaceGesture.DeleteResult deleteOne(long session) {
                if (session != inputSession) return new BackspaceGesture.DeleteResult(false, false);
                return backspaceStep(null);
            }
            public boolean deleteBeforeCaret(long session){
                if(session!=inputSession||pendingCommitInFlight||candidateChoiceInFlight||inputEntryInFlight)return false;
                if(buffer.length()>0){toast("请先确认拼音，再删除光标前内容");return false;}
                BeforeCaretEditor.Preview expected=prefixPreview;
                if(expected==null){toast("无法安全确认当前输入位置，未批量删除");return false;}
                BeforeCaretEditor.Result result;
                EntryField original=keySurfaceSession==session?keySurfaceField:voiceField;
                InputConnection owner=expected.externalOwner();
                byte[] tag=owner==null?null:cursorWatch.prefixTag(original);
                if(owner!=null&&(tag==null||cursorWatch.prefixFull())){
                    toast("无法安全跟踪选区，未批量删除");
                    return false;
                }
                pendingCommitInFlight=true;
                try {
                    result=beforeCaret.deleteBeforeCaret(expected);
                    if(result.state==BeforeCaretEditor.State.UNCERTAIN
                            || result.reason==BeforeCaretEditor.Reason.SELECTION_REJECTED)
                        cursorWatch.afterUncertainPrefix(session,owner,tag,expected.prefixEnd());
                } finally {
                    pendingCommitInFlight=false;
                }
                if(session!=inputSession)return false;
                if(result.state==BeforeCaretEditor.State.APPLIED){editorActions.reset();rebuild();return true;}
                if(result.state==BeforeCaretEditor.State.NO_OP){toast("光标已经在开头");return true;}
                toast(result.state==BeforeCaretEditor.State.UNCERTAIN?"请核对正文和选区，点回要输入的位置。未自动重试":"当前输入位置不支持安全批量删除，原文未主动重试");return false;
            }
            private long previewRevision;
            public void preview(boolean visible) {
                long revision = ++previewRevision;
                BackspaceGesture gesture = backspaceGesture;
                long token = gesture.currentToken();
                if (visible) {
                    BackspaceGesture.DeleteResult last = gesture.lastRepeat();
                    BooleanSupplier field = gesture.targetAtDown();
                    BeforeCaretEditor.Preview prepared = last == null || field == null || last.textAfter == null
                            ? null : beforeCaret.prepareDelete(last.completion, field);
                    if (revision != previewRevision || gesture != backspaceGesture ||
                            gesture.currentToken() != token || gesture.phase() != BackspaceGesture.Phase.BULK_PREVIEW) return;
                    if (prepared == null || last == null || !prepared.follows(last.textAfter, last.caretAfter)
                            || !editorActions.unchangedForDeletion(last.noticeBeforeEdit,
                                    last.caretAfter, last.caretAfter)) {
                        beforeCaret.dismiss(prepared);
                        gesture.cancel(token);
                        return;
                    }
                    if (prepared.externalOwner() != null && cursorWatch.prefixFull()) {
                        beforeCaret.dismiss(prepared);
                        gesture.cancel(token);
                        toast("有多个未核实的选区，请回到原输入框点选插入位置后再输入");
                        return;
                    }
                    prefixPreview = prepared;
                    showDeleteHint(true);
                    return;
                }
                boolean repeating = gesture.phase() == BackspaceGesture.Phase.REPEATING;
                boolean stop = repeating && !beforeCaret.matchesPreview(prefixPreview);
                if (revision != previewRevision || gesture != backspaceGesture) return;
                beforeCaret.dismiss(prefixPreview);
                prefixPreview = null;
                showDeleteHint(false);
                if (stop && revision == previewRevision && gesture == backspaceGesture &&
                        gesture.phase() == BackspaceGesture.Phase.REPEATING) gesture.cancel(token);
            }
        },(delay,action)->{keyHandler.postDelayed(action,delay);return ()->keyHandler.removeCallbacks(action);},ViewConfiguration.getLongPressTimeout(),dp(64),dp(64),ViewConfiguration.get(this).getScaledTouchSlop());
    }
    private void cancelBackspace(){if(backspaceGesture!=null)backspaceGesture.cancel();prefixPreview=null;showDeleteHint(false);}
    private static final String BACKSPACE_DESCRIPTION = "退格；按住加速，上滑提示后松手删除光标前内容";
    private Button backspaceButton(){Button b=button("⌫",this::backspace);b.setContentDescription(BACKSPACE_DESCRIPTION);deleteKey=b;if(inputSurface!=null)inputSurface.backspaceKey(b);return b;}
    private void addBackspace(LinearLayout row,float weight){row.addView(backspaceButton(),new LinearLayout.LayoutParams(0,dp(keyHeight()),weight));}
    private void showDeleteHint(boolean visible){
        if(!visible){if(deleteHint!=null&&deleteHint.getParent() instanceof ViewGroup)((ViewGroup)deleteHint.getParent()).removeView(deleteHint);deleteHint=null;return;}
        if(inputSurface==null)return;
        if(deleteHint==null){deleteHint=new TextView(this);deleteHint.setText("松手删除光标前内容 · 移回取消");deleteHint.setTextSize(14);deleteHint.setTextColor(Color.WHITE);deleteHint.setPadding(dp(12),dp(10),dp(12),dp(10));deleteHint.setMaxLines(2);deleteHint.setMaxWidth(Math.max(dp(160),inputSurface.getWidth()-dp(16)));deleteHint.setClickable(false);deleteHint.setFocusable(false);deleteHint.setAccessibilityLiveRegion(View.ACCESSIBILITY_LIVE_REGION_POLITE);android.graphics.drawable.GradientDrawable background=new android.graphics.drawable.GradientDrawable();background.setColor(Color.rgb(162,43,48));background.setCornerRadius(dp(12));deleteHint.setBackground(background);inputSurface.addView(deleteHint);}
        int top=dp(4);if(deleteKey!=null&&deleteKey.isShown()){android.graphics.Rect bounds=new android.graphics.Rect();deleteKey.getDrawingRect(bounds);try{inputSurface.offsetDescendantRectToMyCoords(deleteKey,bounds);top=Math.max(dp(4),bounds.top-dp(54));}catch(IllegalArgumentException detached){/* pending rebuild: keep hint within the attached surface */}}
        android.widget.FrameLayout.LayoutParams params=new android.widget.FrameLayout.LayoutParams(-2,-2,Gravity.TOP|Gravity.END);params.topMargin=top;params.rightMargin=dp(8);deleteHint.setLayoutParams(params);deleteHint.bringToFront();
    }
    private void undoBeforeCaret(BeforeCaretEditor.UndoTicket ticket){
        if(beforeCaret==null||beforeCaret.undoTicket()!=ticket)return;
        cancelBackspace();
        BeforeCaretEditor.Result result=beforeCaret.undo(ticket);
        if(result.state!=BeforeCaretEditor.State.APPLIED)toast(result.state==BeforeCaretEditor.State.UNCERTAIN?"撤销结果不明，请核对原文；未自动重试":"文字、光标或输入会话已变化，未覆盖当前内容");rebuild();
    }
    private boolean functionLabel(String label){return java.util.Arrays.asList("↵","⌫","⌄","⌃","123","符号","ABC","中","英","密码·英","字母","数学","剪贴板","语音","数学语音","设置","完成","停止","返回","结束英段").contains(label);}
    // Keep the pressed key's editor while its synchronous action still owns the stack.
    private KeyTarget activeKeyTarget;

    /** A queued click belongs to the key surface that created it, not the next editor. */
    private final class KeyTarget {
        private final int session = inputSession;
        private final long generation = emojiViewGeneration;
        private final EntryField field = new EntryField(getCurrentInputEditorInfo());
        private final Object connection = getCurrentInputConnection();

        boolean current() {
            if (connection == null || session != inputSession || generation != emojiViewGeneration) {
                return false;
            }
            return isInputViewShown() && matches(getCurrentInputConnection());
        }

        boolean matches(Object current) {
            return connection != null && connection == current && isInputViewShown()
                    && field.matches(getCurrentInputEditorInfo())
                    && session == inputSession && generation == emojiViewGeneration;
        }
    }

    private Runnable boundKeyAction(Runnable action) {
        long review = voiceReviewRevision;
        KeyTarget target = new KeyTarget();
        return () -> {
            if (target.session != inputSession || target.generation != emojiViewGeneration) return;
            long position = preeditSelection.writeRevision();
            if (adoptPasswordSurface()) return;
            boolean ready = target.current();
            if (ready) {
                cancelBackspace();
                ready = target.current();
            }
            if (ready) {
                if (beforeCaret != null) beforeCaret.invalidate();
                cancelHoldForOtherInput();
                ready = target.current();
            }
            if (!ready) {
                if (target.session == inputSession && target.generation == emojiViewGeneration
                        && cursorWatch.holding()) cursorWatch.discardDraft();
                // A rejected key may be the only observation of a different
                // editor while a voice write or Undo is on the stack.
                if (target.session == inputSession && target.generation == emojiViewGeneration
                        && review == voiceReviewRevision && target.connection != null) {
                    if (voiceReview != null && reviewSession == target.session
                            && reviewConnection == target.connection) {
                        cancelVoice();
                        return;
                    }
                    boolean checking = checkingVoiceUndo != null
                            && checkingVoiceUndo.belongsTo(target.connection, target.session);
                    if (checking || (voiceCommitInFlight && voiceCommitOwner == target.connection)) {
                        // Stop the current operation before its next editor read
                        // or write, including an outstanding receipt check.
                        voiceEditEpoch++;
                        if (checking) checkingVoiceUndo = null;
                    }
                    if (voiceUndo != null && voiceUndo.belongsTo(target.connection, target.session)) {
                        clearVoiceUndo();
                    }
                }
                return;
            }
            if (position != preeditSelection.writeRevision()) return;
            KeyTarget previous = activeKeyTarget;
            activeKeyTarget = target;
            try {
                action.run();
            } finally {
                activeKeyTarget = previous;
            }
        };
    }

    private Button button(String text,Runnable action){
        Button b=(text.equals("↵")||text.equals("⌫")||text.equals("⌄")||text.equals("⌃"))?new GlyphKey(this):new Button(this);b.setText(text);b.setAllCaps(false);b.setTextSize(compact()?14:16);b.setMaxLines(1);b.setHorizontallyScrolling(false);b.setAutoSizeTextTypeUniformWithConfiguration(10,compact()?14:16,1,android.util.TypedValue.COMPLEX_UNIT_SP);b.setTextColor(getColor(R.color.ink));b.setMinWidth(0);b.setMinimumWidth(0);b.setPadding(0,0,0,0);if(functionLabel(text))KeyboardSkin.function(this,b,false);else KeyboardSkin.key(this,b,false);
        Runnable click = boundKeyAction(action);
        b.setOnClickListener(v -> click.run());
        if (text.equals("空格")) {
            b.setContentDescription(password ? "空格" : BuildConfig.BASIC_TYPING_PREVIEW
                    ? "空格；基础输入预览不含语音" : "空格；按住本地语音，松手结束");
            if (inputSurface != null) inputSurface.spaceKey(b);
        }
        return b;
    }
    // Candidate strings are data, never glyph/function/space-key commands.
    private Button candidateButton(String text,int index){Button b=button("",displayedCandidate(index));b.setText(text);return b;}
    private void add(LinearLayout r,String label,float weight,Runnable action){r.addView(button(label,action),new LinearLayout.LayoutParams(0,dp(keyHeight()),weight));}
    private void rebuild(){
        if(!mixedDigitsCurrent())mixedDigitField=null;
        resetEmojiSearchView();
        if(!emojiPanelActive()){emojiSearchKind=null;emojiFavoritesOpen=false;}
        if(root==null)return;
        if (isInputViewShown() && adoptPasswordSurface()) return;
        keySurfaceSession = inputSession;
        keySurfaceField = new EntryField(getCurrentInputEditorInfo());
        rememberEmojiScroll();emojiViewGeneration++;if(voiceHold!=null&&voiceHold.state().showVoiceLayer()){showVoiceHold(voiceHold.state());return;}voiceOverlay=null;if(landscapeViewport!=null)landscapeViewport.setVoiceLayer(null);if(inputSurface!=null){inputSurface.voiceLayer(null);inputSurface.spaceKey(null);inputSurface.backspaceKey(null);}deleteKey=null;root.removeAllViews();root.addView(buildToolbar());
        positionReview=row();positionReview.setVisibility(View.GONE);root.addView(positionReview);
        composition=createUndoLabel(this, voiceUndoTouch);composition.setTextSize(compact()?12:14);composition.setSingleLine(true);composition.setEllipsize(android.text.TextUtils.TruncateAt.START);composition.setTextColor(getColor(R.color.ink));composition.setPadding(dp(8),0,dp(8),0);
        candidateLine=row();add(candidateLine,"‹",.7f,()->{if(page==CandidatePages.ALTERNATIVES||page>0)moveCandidatePage(-1);});candidateScroll=new CandidateScrollPosition(this);candidates=candidateScroll.buttons;candidateLine.addView(candidateScroll,new LinearLayout.LayoutParams(0,dp(keyHeight()),7));expandedSummary=new TextView(this);expandedSummary.setGravity(Gravity.CENTER);expandedSummary.setTextSize(compact()?12:14);expandedSummary.setTextColor(getColor(R.color.muted));candidateLine.addView(expandedSummary,new LinearLayout.LayoutParams(0,dp(keyHeight()),7));candidateToggle=button("⌄",()->{expandedCandidates=!expandedCandidates;if(!expandedCandidates&&page==CandidatePages.ALTERNATIVES)page=0;rebuild();});candidateLine.addView(candidateToggle,new LinearLayout.LayoutParams(0,dp(keyHeight()),.9f));attachCandidateRegion(root,composition,candidateLine,PinyinDisplayPosition.below(PinyinDisplayPosition.read(()->getSharedPreferences("keyboard",0).getInt("pinyinDisplayPosition",PinyinDisplayPosition.ABOVE))));mathSuggestionBar=row();mathSuggestionBar.setVisibility(View.GONE);root.addView(mathSuggestionBar,new LinearLayout.LayoutParams(-1,-2));phraseSuggestionBar=row();phraseSuggestionBar.setVisibility(View.GONE);root.addView(phraseSuggestionBar,new LinearLayout.LayoutParams(-1,-2));
        voiceReviewPanel=null;
        long revision=voiceReviewRevision;
        if(voiceReview!=null&&voiceResultCurrent(reviewConnection,reviewSession,revision,voiceEditEpoch)){
            voiceReviewPanel=column();
            root.addView(voiceReviewPanel);
            TextView transcript=new TextView(this);
            transcript.setText(voiceReviewReason.isEmpty()?getString(R.string.voice_review_default,voiceReview):getString(R.string.voice_review_reason,voiceReviewReason,voiceReview));
            transcript.setTextSize(16);
            transcript.setTextColor(getColor(R.color.ink));
            transcript.setTextIsSelectable(false);
            ScrollView voiceScroll=new ScrollView(this);
            voiceScroll.addView(transcript);
            voiceReviewPanel.addView(voiceScroll,new LinearLayout.LayoutParams(-1,dp(compact()?55:90)));
            LinearLayout review=row();
            Button insert=button("插入语音结果",()->insertVoiceReview(revision));
            insert.setEnabled(reviewCanInsert);
            review.addView(insert,new LinearLayout.LayoutParams(0,dp(keyHeight()),1.6f));
            add(review,"复制结果",1.2f,()->copyVoiceReview(revision));
            add(review,"取消",.8f,()->{if(revision==voiceReviewRevision){cancelVoice();rebuild();}});
            voiceReviewPanel.addView(review);
            if (landscapeViewport != null) {
                landscapeViewport.revealVoiceReview(voiceReviewPanel, review, revision);
            }
        }
        keys=column();root.addView(keys);
        if(phrasesOpen){phraseKeys();}else if(editing){editorKeys();}else if(!expandedCandidates||buffer.length()==0){if(math)mathKeys();else if(numbers)numberKeys();else if(mixedDigitsCurrent())mixedDigitKeys();else letters();}refresh();
    }
    private LinearLayout positionReview;

    private void showPositionReview() {
        cursorWatch.retireReview();
        if (positionReview == null) return;
        positionReview.removeAllViews();
        positionReview.setVisibility(View.GONE);
        if (!cursorWatch.holding()) return;
        LinearLayout original = positionReview;
        long ticket = cursorWatch.draftTicket;
        if (password || (!english && !numbers) || editing || phrasesOpen || math || buffer.length() > 0 || hasVoiceWork()
                || !isInputViewShown() || cursorWatch.windowOwner == null
                || !cursorWatch.liveOwner(inputSession, voiceField, cursorWatch.windowOwner.get())) {
            cursorWatch.discardDraft();
            return;
        }
        if (original != positionReview || ticket != cursorWatch.draftTicket || !cursorWatch.holding()) return;
        String value = cursorWatch.draft;
        Button insert = button("核对光标并输入（30 秒内）\n" + value, () -> {
            if (ticket != cursorWatch.draftTicket || pendingCommitInFlight
                    || inputEntryInFlight || candidateChoiceInFlight) return;
            pendingCommitInFlight = true;
            boolean sent = false;
            try {
                sent = cursorWatch.submit(ticket, this::insertEditorText);
            } catch (RuntimeException uncertain) {
                // Never dispatch the same request again.
            } finally {
                pendingCommitInFlight = false;
            }
            if (!sent && cursorWatch.holding()) toast("请点正文中的插入位置，再核对。选中文字时不会覆盖");
            else if (!sent) toast("编辑器未确认，请核对正文");
            refreshAfterCandidate(sent);
        });
        insert.setMaxLines(2);
        insert.setIncludeFontPadding(false);
        insert.setContentDescription("核对光标并输入 " + value + "，30 秒无新增自动取消");
        Button cancel = button("取消", () -> {
            if (ticket == cursorWatch.draftTicket) {
                cursorWatch.discardDraft();
                refresh();
            }
        });
        cancel.setContentDescription("取消待输入文字");
        if (original == positionReview && ticket == cursorWatch.draftTicket && cursorWatch.holding()) {
            original.addView(insert, new LinearLayout.LayoutParams(0, dp(keyHeight()), 4));
            original.addView(cancel, new LinearLayout.LayoutParams(0, dp(keyHeight()), 1));
            View erase = deleteKey;
            if (erase != null) erase.setContentDescription("退格；只删待输入的最后一个字符，长按也只删一个");
            cursorWatch.redrawDraft = this::showPositionReview;
            cursorWatch.redact = () -> {
                if (erase != null) erase.setContentDescription(BACKSPACE_DESCRIPTION);
                insert.setContentDescription(null);
                insert.setText("");
                original.setVisibility(View.GONE);
                original.removeAllViews();
                if (original == positionReview && toolbar != null && buffer.length() == 0)
                    toolbar.setVisibility(View.VISIBLE);
            };
            toolbar.setVisibility(View.GONE);
            original.setVisibility(View.VISIBLE);
        }
    }


    /** Seven equal slots keep the cursor geometrically centered; input ownership stays in the service. */
    private LinearLayout buildToolbar(){
        toolbar=row();
        // The toolbar corner opens Settings; language switching stays on the bottom row.
        tool(toolbar,ToolbarIcon.Kind.SETTINGS,"设置","打开输入法设置",1,false,()->startActivity(new Intent(this,SettingsActivity.class).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)));
        tool(toolbar,math?ToolbarIcon.Kind.LETTERS:ToolbarIcon.Kind.MATH,math?"字母":"符号",math?"返回字母键盘":"打开常用、英文标点和数学符号",1,math,()->{if(!finishRaw())return;math=!math;numbers=false;phrasesOpen=false;rebuild();});
        tool(toolbar,ToolbarIcon.Kind.CLIPBOARD,"剪贴板与常用语","剪贴板与常用语",1,phrasesOpen,()->{if(!finishRaw())return;editing=false;phrasesOpen=!phrasesOpen;if(phrasesOpen){personalPanel.open();captureClipboard(true);}rebuild();});
        toolbar.addView(cursorButton(),new LinearLayout.LayoutParams(0,dp(48),1));
        voiceButton=tool(toolbar,offlineTask!=null||recognizer!=null?ToolbarIcon.Kind.STOP:ToolbarIcon.Kind.MICROPHONE,offlineTask!=null?"完成":recognizer!=null?"取消设备端中文听写":"语音",recognizer!=null?"取消本次听写":"本地语音输入；也可按住空格说话",1,offlineTask!=null||recognizer!=null,()->{if(password){toast("密码字段不启用语音");return;}startVoice();});voiceButton.setEnabled(!password);if(BuildConfig.BASIC_TYPING_PREVIEW){voiceButton.setContentDescription("语音未包含 · Basic Typing Preview");voiceButton.setTooltipText(PreviewFeatures.VOICE_UNAVAILABLE);}
        // Empty slot balances the three tools left of the center without adding an action.
        toolbar.addView(new Space(this),new LinearLayout.LayoutParams(0,dp(48),1));
        hideButton=tool(toolbar,ToolbarIcon.Kind.HIDE,"收起输入键盘","收起输入键盘",1,false,()->requestHideSelf(0));return toolbar;
    }
    private static void attachCandidateRegion(LinearLayout parent,TextView pinyin,LinearLayout strip,boolean below){if(!below)parent.addView(pinyin);parent.addView(strip);if(below)parent.addView(pinyin);}
    private ImageButton tool(LinearLayout parent,ToolbarIcon.Kind icon,String name,String help,float weight,boolean selected,Runnable action){
        ImageButton b=new ImageButton(this);b.setScaleType(ImageView.ScaleType.CENTER);b.setPadding(0,0,0,0);b.setMinimumWidth(0);b.setMinimumHeight(0);
        b.setContentDescription(name);b.setTooltipText(help);b.setSelected(selected);KeyboardSkin.tool(this,b,selected);setToolIcon(b,icon);
        Runnable click = boundKeyAction(action);
        b.setOnClickListener(v -> click.run());
        parent.addView(b,new LinearLayout.LayoutParams(0,dp(48),weight));return b;
    }
    private void setToolIcon(ImageButton b,ToolbarIcon.Kind icon){
        b.setImageDrawable(new ToolbarIcon(icon,getResources().getDisplayMetrics().density,getColor(R.color.ink)));
        b.setImageTintList(new android.content.res.ColorStateList(new int[][]{new int[]{-android.R.attr.state_enabled},new int[]{}},new int[]{getColor(R.color.muted),getColor(R.color.ink)}));
    }
    private void voiceToolState(String name,ToolbarIcon.Kind icon){
        if(voiceButton==null)return;
        boolean active=icon!=ToolbarIcon.Kind.MICROPHONE;
        voiceButton.setSelected(active);
        KeyboardSkin.tool(this,voiceButton,active);
        voiceButton.setContentDescription(name);
        voiceButton.setTooltipText(name);
        setToolIcon(voiceButton,icon);
    }
    private ImageButton cursorButton(){
        CursorControlButton b=new CursorControlButton(this);b.setImageDrawable(new CursorIcon(getResources().getDisplayMetrics().density,getColor(R.color.ink)));b.setScaleType(ImageView.ScaleType.CENTER);b.setPadding(0,0,0,0);b.setMinimumWidth(0);b.setMinimumHeight(0);b.setContentDescription("光标与文本编辑");b.setSelected(editing);b.setTooltipText("单击编辑面板；按住后左右拖动移动光标");KeyboardSkin.tool(this,b,editing);
        KeyTarget target = new KeyTarget();
        b.setOnClickListener(v -> {
            if (!target.current() || !finishRaw() || !target.current()) return;
            phrasesOpen = false;
            editing = !editing;
            editorActions.reset();
            rebuild();
        });
        b.setOnTouchListener(new View.OnTouchListener() {
            float origin, last;
            boolean held, moved, tracking;
            Runnable arm;
            long gestureDownTime, lastDownTime = Long.MIN_VALUE;
            int pointer = -1;

            private void release() {
                tracking = false;
                pointer = -1;
                if (arm != null) keyHandler.removeCallbacks(arm);
                arm = null;
                b.setPressed(false);
            }

            public boolean onTouch(View v, MotionEvent e) {
                int action = e.getActionMasked();
                // Match the contact clock in VoiceHoldTouchSurface. Old events
                // cannot restart a released drag or end a newer one.
                if (action == MotionEvent.ACTION_DOWN) {
                    if (e.getDownTime() <= lastDownTime) return true;
                    lastDownTime = e.getDownTime();
                } else if (!tracking || e.getDownTime() != lastDownTime) {
                    return true;
                }
                if (!target.current()) {
                    release();
                    return true;
                }
                if (action == MotionEvent.ACTION_DOWN) {
                    release();
                    pointer = e.getPointerId(0);
                    origin = last = e.getX();
                    held = moved = false;
                    tracking = true;
                    gestureDownTime = e.getEventTime();
                    b.setPressed(true);
                    arm = new Runnable() {
                        public void run() {
                            if (this == arm && tracking && target.current() && b.isPressed()) {
                                held = true;
                                toast("左右拖动移动光标；松手结束");
                            }
                        }
                    };
                    keyHandler.postDelayed(arm, android.view.ViewConfiguration.getLongPressTimeout());
                    return true;
                }
                // getX() reads index zero. Never transfer the hold to a
                // second finger or a replacement pointer.
                if (action == MotionEvent.ACTION_POINTER_DOWN || action == MotionEvent.ACTION_POINTER_UP
                        || (action == MotionEvent.ACTION_MOVE && e.findPointerIndex(pointer) != 0)
                        || (action == MotionEvent.ACTION_UP && e.getPointerId(e.getActionIndex()) != pointer)) {
                    release();
                    return true;
                }
                long elapsed = e.getEventTime() - gestureDownTime;
                int timeout = android.view.ViewConfiguration.getLongPressTimeout();
                if (action == MotionEvent.ACTION_MOVE) {
                    held |= elapsed >= timeout;
                    if (!held) return true;
                    float step = Math.max(1, dp(getSharedPreferences("keyboard",0).getInt("cursorStepDp",16)));
                    while (Math.abs(e.getX() - last) >= step) {
                        if (!target.current() || (!moved && !finishRaw()) || !target.current()) {
                            release();
                            break;
                        }
                        moved = true;
                        int direction = e.getX() > last ? 1 : -1;
                        // The drag has its own target; it does not run through
                        // the ordinary button listener. Bind just this step.
                        KeyTarget previous = activeKeyTarget;
                        boolean accepted;
                        activeKeyTarget = target;
                        try {
                            accepted = editorActions.move(direction, false);
                        } finally {
                            activeKeyTarget = previous;
                        }
                        if (!accepted) {
                            if (!target.current()) {
                                // A return to the old field must not resume this contact.
                                release();
                                break;
                            }
                            toast("此编辑器暂不支持精确移动");
                            last = e.getX();
                            break;
                        }
                        last += direction * step;
                    }
                } else if (action == MotionEvent.ACTION_UP || action == MotionEvent.ACTION_CANCEL) {
                    release();
                    if (action == MotionEvent.ACTION_UP && !held && elapsed < timeout
                            && Math.abs(e.getX()-origin) < android.view.ViewConfiguration
                                    .get(WangshuIme.this).getScaledTouchSlop() && target.current()) {
                        b.performClick();
                    }
                }
                return true;
            }
        });
        return b;
    }
    int editorSession(){return inputSession;}
    private void editorResult(boolean ok){if(!ok)toast("当前编辑器未确认此操作，请核对当前位置；未自动重试");}
    private void editorKeys(){
        String[][] labels={{"Tab","复制","↑","粘贴","⌫"},{"开头","←","选择","→","Del"},{"末尾","全选","↓","剪切","返回"}};
        for(int line=0;line<3;line++){LinearLayout r=row();for(int cell=0;cell<5;cell++){final String label=labels[line][cell];Button b=button(label,()->{
            if (("复制".equals(label)||"粘贴".equals(label)||"剪切".equals(label)||"Del".equals(label))
                    && (pendingCommitInFlight || !cursorWatch.readyAfterPrefix())) return;
            switch(label){
            case "Tab":commit("\t");break;
            case "复制":editorResult(!password&&editorActions.menu(android.R.id.copy));break;
            case "粘贴":editorResult(editorActions.menu(android.R.id.paste));break;
            case "剪切":editorResult(!password&&editorActions.menu(android.R.id.cut));break;
            case "全选":editorResult(editorActions.menu(android.R.id.selectAll));break;
            case "←":editorResult(editorActions.move(-1,false));break;case "→":editorResult(editorActions.move(1,false));break;
            case "开头":editorResult(editorActions.move(-1,true));break;case "末尾":editorResult(editorActions.move(1,true));break;
            case "↑":editorResult(editorActions.vertical(KeyEvent.KEYCODE_DPAD_UP));break;case "↓":editorResult(editorActions.vertical(KeyEvent.KEYCODE_DPAD_DOWN));break;
            case "⌫":backspace();break;case "Del":editorResult(editorActions.delete(true));break;
            case "选择":editorResult(editorActions.toggle());rebuild();break;
            case "返回":editing=false;editorActions.reset();rebuild();break;
        }});if(label.equals("⌫"))b=backspaceButton();if(password&&(label.equals("复制")||label.equals("剪切")))b.setEnabled(false);if(label.equals("选择")){b.setSelected(editorActions.selecting);b.setContentDescription(editorActions.selecting?"取消选择并收为光标":"开始选择文字");KeyboardSkin.key(this,b,editorActions.selecting);}r.addView(b,new LinearLayout.LayoutParams(0,dp(keyHeight()+4),1));}keys.addView(r);}
    }
    private void expandedKeys(){
        keys.removeAllViews();ScrollView scroll=new ScrollView(this);LinearLayout grid=column();
        int total=current.length/2;
        for(int start=0;start<total;start+=3){LinearLayout line=row();for(int cell=0;cell<3;cell++){
            final int index=start+cell;
            if(index<total){String value=current[index*2];Button b=candidateButton(value,index);bindCandidateOptions(b,index);b.setAutoSizeTextTypeUniformWithConfiguration(10,candidateTextSizeSp(),1,android.util.TypedValue.COMPLEX_UNIT_SP);b.setTooltipText(shownFuzzy?current[index*2+1]:value);b.setContentDescription("展开候选 "+(index+1)+" "+value);line.addView(b,new LinearLayout.LayoutParams(0,dp(keyHeight()+4),1));}
            else line.addView(new Space(this),new LinearLayout.LayoutParams(0,dp(keyHeight()+4),1));
        }grid.addView(line);}
        scroll.addView(grid);keys.addView(scroll,new LinearLayout.LayoutParams(-1,dp(compact()?100:176)));
        LinearLayout navigation=row();
        boolean alternatives=page==CandidatePages.ALTERNATIVES;
        Button previous=button(getString(R.string.previous_candidate_group),()->moveCandidatePage(-1));
        previous.setEnabled(!alternatives&&page>0);
        navigation.addView(previous,new LinearLayout.LayoutParams(0,dp(keyHeight()),1));
        Button next=button(getString(R.string.next_candidate_group),()->moveCandidatePage(1));
        next.setEnabled(!alternatives&&DataFiles.ready&&lookup(buffer.toString(),page+1).length>0);
        navigation.addView(next,new LinearLayout.LayoutParams(0,dp(keyHeight()),1));
        if(alternatives||canOfferAlternativeCandidates()){
            long generation=shownGeneration;
            Button variants=button(getString(alternatives?R.string.first_candidate_group:R.string.fuzzy_candidate_label),
                    ()->toggleAlternativeCandidates(generation));
            navigation.addView(variants,new LinearLayout.LayoutParams(0,dp(keyHeight()),1.4f));
        }
        addBackspace(navigation,1);keys.addView(navigation);
    }
    private void moveCandidatePage(int direction){
        if(page==CandidatePages.ALTERNATIVES)page=0;
        else if(direction<0&&page>0)page--;
        else if(direction>0&&DataFiles.ready&&lookup(buffer.toString(),page+1).length>0)page++;
        refresh();
    }
    private boolean canOfferAlternativeCandidates(){
        return candidatePages!=null&&candidatePages.hasAlternativeSpellings()
                &&buffer.toString().equals(candidateInput)&&!privateInput();
    }
    private void toggleAlternativeCandidates(long generation){
        if(generation!=shownGeneration||!expandedCandidates||buffer.length()==0||privateInput())return;
        if(page==CandidatePages.ALTERNATIVES){page=0;refresh();return;}
        if(canOfferAlternativeCandidates()){
            page=CandidatePages.ALTERNATIVES;
            refresh();
            if(page!=CandidatePages.ALTERNATIVES)toast(getString(R.string.no_new_fuzzy_candidates));
        }
    }
    private void addCaseKey(LinearLayout row,float weight){ImageButton b=new ImageButton(this,null,android.R.attr.buttonStyle);b.setPadding(0,0,0,0);b.setMinimumWidth(0);b.setMinimumHeight(0);b.setScaleType(ImageView.ScaleType.CENTER);KeyboardSkin.function(this,b,caseMode==2);b.setSelected(caseMode==2);b.setImageDrawable(new CaseIcon(caseMode,getResources().getDisplayMetrics().density,getColor(R.color.ink)));
        KeyTarget target = new KeyTarget();
        b.setOnClickListener(v -> {
            if (!target.current()) return;
            caseMode = (caseMode + 1) % 3;
            rebuild();
        });
        b.setContentDescription(caseMode==0?"小写":caseMode==1?"下一字母大写":"大写锁定");row.addView(b,new LinearLayout.LayoutParams(0,dp(keyHeight()),weight));}
    private void letters(){for(String letters:new String[]{"qwertyuiop","asdfghjkl","zxcvbnm"}){LinearLayout r=row();boolean last=letters.equals("zxcvbnm");if(last)addCaseKey(r,1.5f);for(char c:letters.toCharArray()){String key=String.valueOf(caseMode!=0?Character.toUpperCase(c):c);add(r,key,1,()->{key(key);if(caseMode==1){caseMode=0;rebuild();}});}if(last)addBackspace(r,1.5f);keys.addView(r);}bottom();}
    // Keep the digit surface local to this English segment. Switching the
    // editor's number mode would finish the pending Chinese composition.
    private EntryField mixedDigitField;

    private void openNumberKeys(){
        boolean command=buffer.toString().startsWith("\\");
        if(!command&&!password&&!english&&!math&&!numbers&&MixedComposition.active(buffer)){
            if(preeditOwner==null||preeditField==null)return;
            mixedDigitField=preeditField;
            rebuild();
            return;
        }
        if(!command&&!finishRaw())return;
        numbers=true;
        math=false;
        rebuild();
    }

    private boolean mixedDigitsCurrent(){
        return mixedDigitField!=null&&mixedDigitField==preeditField&&preeditOwner!=null
                &&!english&&!password&&!numbers&&!math&&!editing&&!phrasesOpen
                &&MixedComposition.active(buffer);
    }

    private boolean leaveMixedDigitsIfNeeded(){
        if(mixedDigitField==null||mixedDigitsCurrent())return false;
        mixedDigitField=null;
        rebuild();
        return true;
    }

    private void mixedDigitKeys(){
        for(String line:new String[]{"123-","456_","789."}){
            LinearLayout r=row();
            for(char c:line.toCharArray()){
                String digit=String.valueOf(c);
                add(r,digit,1,()->{if(mixedDigitsCurrent())key(digit);});
            }
            keys.addView(r);
        }
        LinearLayout r=row();
        add(r,"ABC",1,()->{mixedDigitField=null;rebuild();});
        add(r,"0",1,()->{if(mixedDigitsCurrent())key("0");});
        add(r,"结束英段",1,()->{
            if(!mixedDigitsCurrent())return;
            if(buffer.length()>=128){toast("组合已满，请退格后结束英段");return;}
            key("`");
        });
        addBackspace(r,1);
        keys.addView(r);
    }
    private void numberKeys(){
        LinearLayout layout=row();LinearLayout sidebar=column();ScrollView symbols=new ScrollView(this);symbols.setContentDescription("数字面板常用数学符号，可上下滚动");LinearLayout list=column();for(String symbol:MathSidebar.load(this)){Button b=button(symbol,()->key(symbol));b.setContentDescription("数字面板符号 "+symbol);list.addView(b,new LinearLayout.LayoutParams(-1,dp(keyHeight())));}symbols.addView(list);sidebar.addView(symbols,new LinearLayout.LayoutParams(-1,dp(keyHeight()*3)));Button more=button("符号",()->{numbers=false;math=true;rebuild();});sidebar.addView(more,new LinearLayout.LayoutParams(-1,dp(keyHeight())));layout.addView(sidebar,new LinearLayout.LayoutParams(dp(48),-2));
        LinearLayout grid=column();for(String line:new String[]{"1 2 3","4 5 6","7 8 9"}){LinearLayout r=row();for(String key:line.split(" "))add(r,key,1,()->key(key));grid.addView(r);}LinearLayout last=row();add(last,"返回",1,()->{numbers=false;math=false;rebuild();});add(last,"0",1,()->key("0"));add(last,".",1,()->key("."));grid.addView(last);layout.addView(grid,new LinearLayout.LayoutParams(0,-2,3));
        LinearLayout actions=column();actions.addView(backspaceButton(),new LinearLayout.LayoutParams(-1,dp(keyHeight())));actions.addView(button("空格",this::space),new LinearLayout.LayoutParams(-1,dp(keyHeight())));Button enter=button("↵",this::enter);enter.setContentDescription("回车：根据设置和应用输入类型执行");actions.addView(enter,new LinearLayout.LayoutParams(-1,dp(keyHeight()*2)));layout.addView(actions,new LinearLayout.LayoutParams(0,-2,1));keys.addView(layout);
    }
    private void rememberEmojiScroll(){
        if(emojiOuterScroll!=null){EmojiScrollMemory.Offsets pending=emojiPendingOffsets;emojiScrollMemory.save(emojiScrollSession,emojiScrollSymbol,emojiScrollCategory,pending==null?emojiOuterScroll.getScrollX():pending.outer,pending==null?(emojiTabsScroll==null?0:emojiTabsScroll.getScrollX()):pending.tabs,pending==null?(emojiItemsScroll==null?0:emojiItemsScroll.getScrollY()):pending.items);}
        emojiOuterScroll=null;emojiTabsScroll=null;emojiItemsScroll=null;emojiPendingOffsets=null;
    }
    private boolean emojiPanelActive(){return math&&(symbolCategory.equals("表情")||symbolCategory.equals("颜文字"))&&!phrasesOpen&&!editing&&(!expandedCandidates||buffer.length()==0);}
    private void resetEmojiSearchView() {
        if(emojiSearchView!=null)emojiSearchView.reset();
        emojiSearchView=null;
    }
    private void clearEmojiSearch() {
        resetEmojiSearchView();
        emojiSearchKind=null;
        emojiFavoritesOpen=false;
    }
    private PersonalStore.FavoriteSnapshot emojiFavorites() {
        try{return PersonalStore.get(this).favoriteSnapshot();}
        catch(java.io.IOException unavailable){return null;}
    }
    private void mathKeys(){
        final long viewGeneration=emojiViewGeneration;final int viewSession=inputSession;
        HorizontalScrollView tabs=new HorizontalScrollView(this);tabs.setContentDescription("符号分类，可左右滚动");LinearLayout categories=row();Button selectedTab=null;
        for(String category:SymbolPanelCatalog.categories()){Button b=button(SymbolPanelCatalog.label(category),()->{if(viewGeneration!=emojiViewGeneration||viewSession!=inputSession)return;if((category.equals("表情")||category.equals("颜文字"))&&!finishRaw())return;clearEmojiSearch();symbolCategory=category;rebuild();});boolean selected=category.equals(symbolCategory);b.setSelected(selected);b.setContentDescription(SymbolPanelCatalog.label(category)+(selected?"，已选中":"，符号分类"));KeyboardSkin.function(this,b,selected);if(selected)selectedTab=b;categories.addView(b,new LinearLayout.LayoutParams(dp(72),dp(compact()?28:36)));}tabs.addView(categories);keys.addView(tabs);
        if(!emojiPanelActive())revealSymbolTab(tabs,selectedTab,viewSession,viewGeneration);
        emojiOuterScroll=tabs;emojiScrollSession=inputSession;emojiScrollSymbol=symbolCategory;emojiScrollCategory=symbolCategory.equals("颜文字")?"颜文字":emojiCategory;
        if(emojiPanelActive()){
            final int session=inputSession;final long generation=emojiViewGeneration,selection=emojiSelectionRevision;final InputConnection editor=getCurrentInputConnection();
            final BooleanSupplier panelField = editorActions.captureTarget();
            EmojiCatalog.Kind kind=symbolCategory.equals("颜文字")?EmojiCatalog.Kind.KAOMOJI:EmojiCatalog.Kind.EMOJI;
            String selected=kind==EmojiCatalog.Kind.KAOMOJI?"颜文字":emojiCategory;
            final boolean searching=emojiSearchKind==kind;
            final boolean favoritesAllowed=!privateInput();
            final boolean showingFavorites=emojiFavoritesOpen&&favoritesAllowed&&!searching;
            final PersonalStore.FavoriteSnapshot favorites=showingFavorites?emojiFavorites():null;
            EmojiSelection.Host guard=new EmojiSelection.Host(){
                public long session(){return inputSession;}public long generation(){return emojiViewGeneration;}public long selectionRevision(){return emojiSelectionRevision;}public Object connection(){return getCurrentInputConnection();}public boolean active(){return emojiPanelActive() && panelField.getAsBoolean();}
                public long actionRevision() { return preeditSelection.writeRevision(); }
                public boolean send(Object expected,String text){
                    long position = preeditSelection.writeRevision();
                    long composition = preeditSelection.compositionRevision();
                    if (hostReportsComposing() || !panelField.getAsBoolean()) return false;
                    cancelBackspace();if(beforeCaret!=null)beforeCaret.invalidate();cancelHoldForOtherInput();if(hasVoiceWork())cancelVoice();
                    if (!cursorWatch.confirmPosition(editor)) return false;
                    if(showingFavorites&&(favorites==null||privateInput()||personalRevision()!=favorites.revision))return false;
                    if(session!=inputSession||generation!=emojiViewGeneration||selection!=emojiSelectionRevision||editor==null||expected!=editor||editor!=getCurrentInputConnection()||!emojiPanelActive()||!isInputViewShown()||session!=inputSession||generation!=emojiViewGeneration||selection!=emojiSelectionRevision)return false;
                    // The last field check can reenter the service. Only local
                    // checks may separate it from publishing this exact action.
                    return panelField.getAsBoolean() && session == inputSession
                            && generation == emojiViewGeneration && selection == emojiSelectionRevision
                            && composition == preeditSelection.compositionRevision() && emojiPanelActive()
                            && position == preeditSelection.writeRevision()
                            && insertEditorText(editor, text);
                }
            };
            EmojiSelection.Token token=EmojiSelection.capture(guard);
            java.util.List<EmojiCatalog.Item> favoriteItems=new java.util.ArrayList<>();
            if(favorites!=null)for(String glyph:favorites.glyphs){
                EmojiCatalog.Item item=EmojiCatalog.find(glyph);
                if(item.kind==kind)favoriteItems.add(item);
            }
            EmojiPanel.Host host=new EmojiPanel.Host(){
                public void bind(ScrollView items,HorizontalScrollView innerTabs){emojiItemsScroll=items;emojiTabsScroll=innerTabs;}
                public void category(String name){if(!EmojiSelection.current(guard,token)){toast("输入位置已变化，请重新选择");return;}emojiCategory=name;rebuild();}
                public void openSearch(){
                    if(!EmojiSelection.current(guard,token)||!isInputViewShown())return;
                    emojiSearchKind=kind;
                    rebuild();
                }
                public void closeSearch(){
                    if(!EmojiSelection.current(guard,token)||!isInputViewShown())return;
                    clearEmojiSearch();
                    rebuild();
                }
                public void favorites(boolean open){
                    if(!EmojiSelection.current(guard,token)||!isInputViewShown()||privateInput())return;
                    emojiFavoritesOpen=open;
                    rebuild();
                }
                public void manageFavorites(){
                    if(!showingFavorites||!EmojiSelection.current(guard,token)||!isInputViewShown()||privateInput())return;
                    startActivity(new Intent(WangshuIme.this,PersonalActivity.class)
                            .putExtra("favorites",true).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK));
                }
                public void choose(EmojiCatalog.Item item){
                    if(item.kind!=kind)return;
                    if(showingFavorites){
                        if(!EmojiSelection.current(guard,token)||!isInputViewShown())return;
                        if(privateInput()||favorites==null||!favoriteItems.contains(item)
                                ||personalRevision()!=favorites.revision){
                            toast("收藏已变化，请重新选择");
                            rebuild();
                            return;
                        }
                    }else if(!searching&&!EmojiCatalog.category(selected).contains(item))return;
                    EmojiSelection.Outcome result=EmojiSelection.select(guard,token,item.text);
                    if(result==EmojiSelection.Outcome.STALE)toast("输入位置已变化，请重新选择");
                    else if(result==EmojiSelection.Outcome.UNCERTAIN)toast("插入结果未确认，请检查；不会自动重试");
                }
            };
            if(searching){
                tabs.setVisibility(View.GONE);
                emojiOuterScroll=null;
                emojiSearchView=new EmojiPanel.Search(this,kind,compact(),host);
                keys.addView(emojiSearchView.view);
                return;
            }
            keys.addView(EmojiPanel.build(this,kind,selected,compact(),showingFavorites,
                    favoritesAllowed?favoriteItems:null,host));
            final ScrollView items=emojiItemsScroll;final HorizontalScrollView innerTabs=emojiTabsScroll;final String viewSymbol=symbolCategory,viewCategory=showingFavorites?"收藏":selected;
            emojiScrollCategory=viewCategory;
            EmojiScrollMemory.Offsets offsets=emojiScrollMemory.get(inputSession,viewSymbol,viewCategory);
            emojiPendingOffsets=offsets;
            tabs.addOnLayoutChangeListener(new View.OnLayoutChangeListener(){public void onLayoutChange(View view,int left,int top,int right,int bottom,int oldLeft,int oldTop,int oldRight,int oldBottom){view.removeOnLayoutChangeListener(this);view.post(()->{if(inputSession!=session||emojiViewGeneration!=generation||emojiOuterScroll!=tabs||emojiItemsScroll!=items||emojiTabsScroll!=innerTabs||emojiPendingOffsets!=offsets||!emojiPanelActive()||!symbolCategory.equals(viewSymbol))return;tabs.scrollTo(offsets.outer,0);if(innerTabs!=null)innerTabs.scrollTo(offsets.tabs,0);if(items!=null)items.scrollTo(0,offsets.items);emojiPendingOffsets=null;});}});
        }else{
            ScrollView scroll=new ScrollView(this);LinearLayout rows=column();final InputConnection symbolEditor=getCurrentInputConnection();String[] builtins=SymbolPanelCatalog.builtinSymbols(symbolCategory);String[] values=builtins!=null?builtins:DataFiles.ready?NativeBridge.symbols(symbolCategory):new String[0];LinearLayout r=null;for(int i=0;i<values.length;i+=2){if((i/2)%6==0){r=row();rows.addView(r);}String symbol=values[i],alias=values[i+1];Button b=symbolButton(symbol,alias,builtins!=null,viewSession,viewGeneration,symbolEditor);r.addView(b,new LinearLayout.LayoutParams(0,dp(keyHeight()),1));}if(r!=null){int remainder=(values.length/2)%6;if(remainder!=0)for(int empty=remainder;empty<6;empty++)r.addView(new Space(this),new LinearLayout.LayoutParams(0,dp(keyHeight()),1));}scroll.addView(rows);keys.addView(scroll,new LinearLayout.LayoutParams(-1,dp(compact()?72:152)));
        }
        if(!compact()){LinearLayout control=row();add(control,"\\ 命令",1,this::startLocalCommand);addBackspace(control,1);keys.addView(control);}bottom();
    }
    private Button symbolButton(String symbol,String alias,boolean builtin,int session,long generation,InputConnection owner){
        Button button=button(symbol,()->{});
        button.setContentDescription(builtin?alias+" "+symbol:symbol+" \\"+alias);
        // Override the generic pre-action wrapper: reject a stale view before cancellation.
        BooleanSupplier field = editorActions.captureTarget();
        button.setOnClickListener(v -> chooseSymbol(symbol, session, generation, owner, field));
        return button;
    }
    private void chooseSymbol(String value, int session, long generation, InputConnection owner,
                              BooleanSupplier field) {
        long position = preeditSelection.writeRevision();
        if (session != inputSession || generation != emojiViewGeneration || !field.getAsBoolean()
                || position != preeditSelection.writeRevision()) return;
        if (!writeDisplayedAction(owner, session, null,
                () -> isInputViewShown() && generation == emojiViewGeneration
                        && math && !editing && !phrasesOpen && field.getAsBoolean(), value, 0))
            toast("输入状态或结果未确认，请核对编辑器；未自动重试");
    }
    /** A delayed layout callback cannot move a newer session or rebuilt panel. */
    private void revealSymbolTab(HorizontalScrollView tabs,View selected,int session,long generation){
        if(selected==null)return;
        tabs.addOnLayoutChangeListener(new View.OnLayoutChangeListener(){public void onLayoutChange(View view,int left,int top,int right,int bottom,int oldLeft,int oldTop,int oldRight,int oldBottom){
            view.removeOnLayoutChangeListener(this);view.post(()->{
                if(inputSession!=session||emojiViewGeneration!=generation||emojiOuterScroll!=tabs||!math||editing||phrasesOpen||emojiPanelActive())return;
                tabs.scrollTo(SymbolPanelCatalog.visibleOffset(tabs.getScrollX(),tabs.getWidth(),selected.getLeft(),selected.getRight()),0);
            });
        }});
    }
    private void bottom(){LinearLayout r=row();if(compact())add(r,"\\",.8f,()->{math=false;numbers=false;key("\\");rebuild();});
        add(r,math?"ABC":"符号",1,()->{if(!finishRaw())return;math=!math;numbers=false;rebuild();});add(r,"123",1,this::openNumberKeys);
        boolean languageLeft=LanguageKeyPosition.left(LanguageKeyPosition.read(()->getSharedPreferences("keyboard",0).getInt("languageKeyPosition",LanguageKeyPosition.RIGHT)));
        add(r,english||password?",":"，",.8f,()->punctuation(','));if(languageLeft)addLanguageKey(r);add(r,"空格",3,this::space);add(r,english||password?".":"。",.8f,()->punctuation('.'));if(!languageLeft)addLanguageKey(r);
        if(compact()&&math)addBackspace(r,1);addEnterKey(r,1);keys.addView(r);
    }
    private void addEnterKey(LinearLayout r,float weight){Button enter=button("↵",this::enter);enter.setContentDescription("回车：有拼音时确认候选；其他情况根据设置和应用输入类型执行");r.addView(enter,new LinearLayout.LayoutParams(0,dp(keyHeight()),weight));}
    private void addLanguageKey(LinearLayout r){
        KeyTarget segment = new KeyTarget();
        Button language=button(english||password?"英":"中",()->{if(!finishRaw())return;english=!english;rebuild();});language.setOnLongClickListener(v->{if(!segment.current()||password||english||math||numbers||buffer.toString().startsWith("\\"))return true;cancelBackspace();
            if (!segment.current()) return true;
            if(beforeCaret!=null)beforeCaret.invalidate();
            cancelHoldForOtherInput();
            if (!segment.current()) return true;
            key("`");toast(MixedComposition.active(buffer)?"英段：原样输入英文；再次长按中英键返回拼音，空格在英段内保留":"已返回拼音段；空格确认整条中英候选");return true;});language.setTooltipText("短按切换中英；中文模式长按开始或结束原文英段");language.setContentDescription(password?"密码字段使用英文直输":"中英文切换；长按开始或结束组合内的英文字面段");language.setEnabled(!password);r.addView(language,new LinearLayout.LayoutParams(0,dp(keyHeight()),1));
    }
    private void key(String key){
        if(inputEntryInFlight||pendingCommitInFlight||candidateChoiceInFlight)return;
        inputEntryInFlight=true;
        try{
            TextWrite selected=new TextWrite(this);inputEntry=selected;
            if(selected.owner==null||!prepareTextWrite(selected,false))return;
            boolean command=selected.raw.startsWith("\\");
            if(password||(english&&!command)||((numbers||math)&&!command)){
                if(finishEntry(selected))commitEntry(new TextWrite(selected,""),key);return;
            }
            char c=key.length()==1?key.charAt(0):0;
            if(!command&&(c=='`'||(MixedComposition.active(selected.raw)&&MixedComposition.literalKey(key)))){
                if(buffer.length()+key.length()<=128){buffer.append(key);page=0;
                    updateEntryComposition(new TextWrite(selected,buffer.toString()));
                }return;
            }
            if(c=='\\'){
                if(!finishEntry(selected))return;
                if(!selected.suffixCurrent.getAsBoolean()){
                    toast("命令未开始，请核对正文和光标位置");
                    return;
                }
                buffer.append(c);page=0;updateEntryComposition(new TextWrite(selected,buffer.toString()));return;
            }
            if((c>='a'&&c<='z')||(c>='A'&&c<='Z')||c=='\''||(command&&c>='0'&&c<='9')){
                if(buffer.length()<128){buffer.append(c);page=0;updateEntryComposition(new TextWrite(selected,buffer.toString()));}
            }else{
                boolean ready=candidatesReady();if(!textWriteCurrent(selected,selected.raw)||!ready)return;
                if(!selected.raw.isEmpty()&&!chooseEntry(selected))return;
                commitEntry(new TextWrite(selected,""),key);
            }
        }catch(RuntimeException uncertain){textWriteWarning(PendingTextCommit.Result.UNCERTAIN);}
        finally{inputEntry=null;inputEntryInFlight=false;}
    }
    private boolean candidatesReady(){if(buffer.length()==0||DataFiles.ready)return true;toast("词典尚在准备，拼音已保留，请稍后按空格确认；也可切换英文");return false;}
    private void punctuation(char c){
        if(!english&&!password&&MixedComposition.active(buffer)){key(String.valueOf(c));return;}
        if(inputEntryInFlight||pendingCommitInFlight||candidateChoiceInFlight)return;
        inputEntryInFlight=true;
        try{
            TextWrite selected=new TextWrite(this);inputEntry=selected;
            if(selected.owner==null||!textWriteCurrent(selected,selected.raw))return;
            boolean ready=candidatesReady();if(!textWriteCurrent(selected,selected.raw)||!ready)return;
            if(!selected.raw.isEmpty()&&!chooseEntry(selected))return;
            String value=DataFiles.ready?NativeBridge.punctuation(c,!english&&!password&&!math&&!numbers):String.valueOf(c);
            commitEntry(new TextWrite(selected,""),value);
        }catch(RuntimeException uncertain){textWriteWarning(PendingTextCommit.Result.UNCERTAIN);}
        finally{inputEntry=null;inputEntryInFlight=false;}
    }
    private void discardPreedit(){
        preeditOwner=null;preeditField=null;preeditSnapshot=null;
        buffer.setLength(0);
        page=0;
        shownGeneration++;
    }
    // UI-only: cancellation must clear the listening label even for direct commits
    // that do not rebuild candidates. Do not query editors or restart associations here.
    private void refreshCompositionStatus(){
        if(composition==null)return;
        if(showVoiceUndo())return;
        BeforeCaretEditor.UndoTicket bulkUndo=beforeCaret!=null&&buffer.length()==0?beforeCaret.undoTicket():null;
        voiceUndoTouch.bind(composition, bulkUndo);
        if(bulkUndo!=null){
            composition.setText("已删除光标前内容 · 点此撤销");
            composition.setContentDescription("撤销本次删除光标前内容");
            composition.setTextColor(getColor(R.color.accent));
            composition.setMinHeight(dp(36));
            composition.setOnClickListener(view -> {
                if (voiceUndoTouch.accepts(view, bulkUndo)) undoBeforeCaret(bulkUndo);
            });
            return;
        }
        composition.setText((offlineTask!=null||recognizer!=null)?voiceState:buffer.length()>0?MixedComposition.display(buffer.toString()):editing?"光标与文本编辑 · 按住中央按钮左右移动":numbers?"数字与常用符号 · 左侧可滚动":DataFiles.ready?"本地中文 · "+(math?"数学符号":english||password?"英文直输":"拼音 / \\数学命令"):DataFiles.failure.isEmpty()?"本地词典正在加载…":"词典初始化失败 · 可切英文，请打开设置");
        composition.setContentDescription(null);
        composition.setTextColor(getColor(buffer.length()>0||offlineTask!=null||recognizer!=null?R.color.ink:R.color.muted));
        composition.setTextSize(compact()?12:buffer.length()>0?14:12);
        composition.setMinHeight(0);
        composition.setOnClickListener(null);
    }
    private void refresh(){
        if(root==null||composition==null||candidates==null)return;
        if(leaveMixedDigitsIfNeeded())return;
        if(expandedCandidates&&buffer.length()==0){expandedCandidates=false;rebuild();return;}if(toolbar!=null)toolbar.setVisibility(buffer.length()==0?View.VISIBLE:View.GONE);showPositionReview();if(candidateLine!=null)candidateLine.setVisibility(buffer.length()>0?View.VISIBLE:View.GONE);if(candidateScroll!=null)candidateScroll.setVisibility(expandedCandidates?View.GONE:View.VISIBLE);if(expandedSummary!=null)expandedSummary.setVisibility(expandedCandidates?View.VISIBLE:View.GONE);if(candidateToggle!=null){candidateToggle.setText(expandedCandidates?"⌃":"⌄");candidateToggle.setContentDescription(expandedCandidates?"收回候选框":"展开候选框");}if(hideButton!=null)hideButton.setVisibility(buffer.length()==0?View.VISIBLE:View.GONE);refreshCompositionStatus();
        // Retire captured taps before removing the buttons. A synchronous
        // callback may paint a newer composition while this row is clearing.
        final long rendering=++shownGeneration;
        candidates.removeAllViews();
        if(rendering!=shownGeneration)return;
        shownDictionaryReady=DataFiles.ready;current=!password&&shownDictionaryReady&&buffer.length()>0?lookup(buffer.toString(),page):new String[0];if(page==CandidatePages.ALTERNATIVES&&current.length==0){
            page=0;
            if(!password&&shownDictionaryReady&&buffer.length()>0)current=lookup(buffer.toString(),page);
        }
        if(candidateScroll!=null){
            boolean newGroup=shownSession!=inputSession||shownPage!=page||shownModes!=candidateModes()
                    ||!shownInput.contentEquals(buffer);
            CandidateScrollPosition previous=candidateScroll;
            candidateScroll=previous.forGroup(candidateLine,newGroup,current.length==0);
            candidates=candidateScroll.buttons;
            if(candidateScroll!=previous){
                candidateScroll.replace(candidateLine,previous);
                if(rendering!=shownGeneration)return;
            }
        }
        snapshotCandidateDisplay();
        if(expandedSummary!=null){
            expandedSummary.setText(page==CandidatePages.ALTERNATIVES?getString(R.string.fuzzy_candidate_label):
                    getString(R.string.candidate_page_summary,getString(currentPageFuzzy?R.string.fuzzy_candidate_label:R.string.candidate_label),String.valueOf(page+1)));
        }for(int i=0;i<current.length;i+=2){int n=i/2;Button b=candidateButton(current[i],n);bindCandidateOptions(b,n);b.setAutoSizeTextTypeWithDefaults(TextView.AUTO_SIZE_TEXT_TYPE_NONE);b.setTextSize(candidateTextSizeSp());b.setPadding(dp(12),0,dp(12),0);b.setMinWidth(dp(48));b.setMinimumWidth(dp(48));b.setContentDescription("候选 "+(n+1)+" "+current[i]);if(currentPageFuzzy)b.setTooltipText(current[i+1]);candidates.addView(b,new LinearLayout.LayoutParams(-2,dp(keyHeight())));}if(expandedCandidates)expandedKeys();if(mathAssociation!=null)mathAssociation.request();if(phraseAssociation!=null)phraseAssociation.request();}
    private void clearCandidatePages(){candidatePages=null;candidateInput=null;candidatePersonal=null;candidateRules=null;currentPageFuzzy=false;candidateRevision=-1;candidateLearningRevision=-1;candidateLearned=null;}
    private String[] lookup(String input,int requestedPage){
        currentPageFuzzy=false;
        boolean alternatives=requestedPage==CandidatePages.ALTERNATIVES;
        if(alternatives&&(privateInput()||input.startsWith("\\")||MixedComposition.present(input)))return new String[0];
        if(input.startsWith("\\")){candidateRevision=-1;return NativeBridge.lookup(input,requestedPage);}
        if(MixedComposition.present(input)){candidateRevision=personalRevision();candidateLearningRevision=learningRevision();candidateRules=FuzzySettingsActivity.enabledPairs(this);return NativeBridge.lookup(input,requestedPage);}
        try{
            PersonalStore store = PersonalStore.get(this);
            long revision = store.revision();
            Map<String, PersonalStore.PinyinOrigin> personal = store.pinyinSources(input);
            long learning = learningRevision();
            String[] learned = learnedCandidates(input);
            Set<FuzzyPinyin.Pair> rules=FuzzySettingsActivity.enabledPairs(this);
            int modes=candidateModes();
            if (candidatePages == null || !input.equals(candidateInput) || candidateSession != inputSession
                    || candidateModes != modes || candidateRevision != revision || candidateLearningRevision != learning
                    || !Arrays.equals(learned, candidateLearned) || !personal.equals(candidatePersonal)
                    || !rules.equals(candidateRules)) {
                LinkedHashMap<String, String> initialValues = new LinkedHashMap<>();
                for (String word : learned) {
                    boolean pinned = false;
                    try {
                        pinned = LearningStore.get(this).pinned(input, word);
                    } catch (java.io.IOException unavailable) {
                        // A read failure cannot assert the pinned status.
                    }
                    initialValues.put(word, pinned ? "个人固定" : "个人常用");
                }
                for (Map.Entry<String, PersonalStore.PinyinOrigin> item : personal.entrySet()) {
                    String label = item.getValue() == PersonalStore.PinyinOrigin.SHORTCUT ? "常用语" : "个人";
                    initialValues.putIfAbsent(item.getKey(), label);
                }
                String[] initial = new String[initialValues.size()*2];
                int at = 0;
                for (Map.Entry<String, String> item : initialValues.entrySet()) {
                    initial[at++] = item.getKey();
                    initial[at++] = item.getValue();
                }
                List<String> expanded=FuzzyPinyin.forInput(input,rules,FuzzyPinyin.DEFAULT_CAP,!english&&!numbers&&!math&&!password,password,math);
                List<String> variants=expanded.size()>1?new ArrayList<>(expanded.subList(1,expanded.size())):Collections.emptyList();
                candidatePages=new CandidatePages(initial,n->NativeBridge.lookup(input,n),variants,key->fuzzyCandidates(key));
                candidateLearningRevision = learning;
                candidateLearned = learned.clone();
                candidateRevision = revision;
                candidateInput = input;
                candidatePersonal = personal;
                candidateRules = rules;
                candidateSession = inputSession;
                candidateModes = modes;
            }
            String[] values=alternatives?candidatePages.alternatives():candidatePages.page(requestedPage);
            currentPageFuzzy=alternatives?values.length>0:candidatePages.isFuzzyPage(requestedPage);
            return values;
        }catch(java.io.IOException|RuntimeException unavailable){
            clearCandidatePages();
            return alternatives?new String[0]:NativeBridge.lookup(input,requestedPage);
        }
    }
    private String[] fuzzyCandidates(String key){
        LinkedHashMap<String,String> values=new LinkedHashMap<>();
        try{for(String word:PersonalStore.get(this).words(key)){if(values.size()>=9)break;values.put(word,"模糊 "+key);}}catch(java.io.IOException unavailable){/* Exact/native candidates remain available. */}
        String[] base=NativeBridge.lookupFuzzyVariant(key);for(int i=0;i+1<base.length&&values.size()<9;i+=2)if(!values.containsKey(base[i]))values.put(base[i],"模糊 "+key);
        ArrayList<String> result=new ArrayList<>();for(Map.Entry<String,String> value:values.entrySet()){result.add(value.getKey());result.add(value.getValue());}return result.toArray(new String[0]);
    }
    private void phraseKeys(){keys.addView(personalPanel.build(compact(),keyHeight()));}
    public Context context(){return this;}
    public boolean insert(Object candidate,String value){
        if(pendingCommitInFlight||candidateChoiceInFlight||inputEntryInFlight||
                value==null||value.isEmpty()||buffer.length()!=0)return false;
        pendingCommitInFlight=true;
        boolean hadUndo=false;
        try{
            long readMark = editorActions.readMark();
            long selection=emojiSelectionRevision;
            if (!splitCurrent(candidate) || !cursorWatch.readyAfterPrefix()) return false;
            EditorActions.LocalWrite local = EditorActions.localWrite(((SplitOwner)candidate).target);
            SplitSelection.Snapshot before=snapshotSplit(candidate);
            if(before==null||selection!=emojiSelectionRevision||buffer.length()!=0)return false;
            InputConnection editor=((SplitOwner)candidate).connection;

            int start=Math.min(before.start,before.end),end=Math.max(before.start,before.end);
            String expected=before.text.substring(0,start)+value+before.text.substring(end);
            int caret=start+value.length();
            if(expected.length()>32768||!EditorActions.validUtf16(value))return false;

            hadUndo=beforeCaret!=null&&beforeCaret.hasUndo();
            if(beforeCaret!=null)beforeCaret.invalidate();
            if(hasVoiceWork())cancelVoice();
            // Cleanup can change the selection or text even while the connection stays the same.
            BooleanSupplier position = editorActions.trackReplacement(before.start, before.end);
            if(!SplitSelection.Snapshot.matches(snapshotSplit(candidate),before.text,before.start,before.end)||
                    selection!=emojiSelectionRevision||buffer.length()!=0)return false;
            if (!EditorActions.matchesReplacement(editor, before.text, before.start, before.end,
                    () -> splitCurrent(candidate) && position.getAsBoolean()
                            && selection == emojiSelectionRevision && buffer.length() == 0
                            && !hostReportsComposing())) return false;
            SplitOwner owner = (SplitOwner) candidate;
            if (!owner.sourceCurrent() || !splitCurrent(owner) || !position.getAsBoolean()
                    || selection != emojiSelectionRevision || buffer.length() != 0
                    || hostReportsComposing()) return false;
            // Reading a history row may yield to the host. Do not use the
            // position captured before that read to authorize a later write.
            if (local == null && owner.clipboard != null
                    && (!SplitSelection.Snapshot.matches(snapshotSplit(owner), before.text, before.start, before.end)
                    || !EditorActions.matchesReplacement(editor, before.text, before.start, before.end,
                            () -> splitCurrent(owner) && position.getAsBoolean()
                                    && selection == emojiSelectionRevision && buffer.length() == 0
                                    && !hostReportsComposing()))) return false;
            // Relative reads can straddle a selection change. Finish with one
            // coherent document and both endpoints, without dropping a veto
            // from an earlier channel. Local writes check this on the view.
            if (local == null && (!SplitSelection.Snapshot.matches(snapshotSplit(owner),
                    before.text, before.start, before.end) || !position.getAsBoolean()
                    || selection != emojiSelectionRevision || buffer.length() != 0)) return false;
            if (!editorActions.unchangedSinceRead(readMark, before.start, before.end)
                    || !owner.phraseCurrent()) return false;
            BooleanSupplier receipt = local == null
                    ? EditorActions.watchEdit(owner.target, null, before.start, before.end, caret)
                    : () -> true;
            boolean applied = local == null ? editor.commitText(value, 1)
                    : local.replace(before.text, before.start, before.end, start, end, value, caret,
                            () -> ((SplitOwner) candidate).sourceCurrent() && splitCurrent(candidate)
                                    && position.getAsBoolean() && selection == emojiSelectionRevision
                                    && buffer.length() == 0 && !hostReportsComposing()
                                    && editorActions.unchangedSinceRead(readMark, before.start, before.end)
                                    && owner.phraseCurrent());
            if (applied && local != null) ((SplitOwner) candidate).confirmRevision();
            // Even a matching final snapshot cannot clear a conflicting
            // transition that arrived inside commit or readback. Never retry.
            return applied && receipt.getAsBoolean()
                    && SplitSelection.Snapshot.matches(snapshotSplit(candidate),expected,caret,caret)
                    && receipt.getAsBoolean();
        }catch(RuntimeException uncertain){
            return false; // A request may already have applied.
        }finally{
            try{if(hadUndo)refresh();}
            finally{pendingCommitInFlight=false;}
        }
    }
    public void close(){phrasesOpen=false;personalPanel.resetSplit();rebuild();}
    public void redraw(){rebuild();}
    public boolean privateInput() {
        EditorInfo info = getCurrentInputEditorInfo();
        return password || info == null || passwordType(info.inputType)
                || (info.imeOptions & EditorInfo.IME_FLAG_NO_PERSONALIZED_LEARNING) != 0;
    }
    public SplitSelection.Snapshot snapshot(){try{return snapshotFrom(getCurrentInputConnection());}catch(RuntimeException unavailable){return null;}}
    private SplitSelection.Snapshot snapshotFrom(InputConnection connection,boolean... unsafeBoundary) {
        try {
            return privateInput() ? null : connectionSnapshot(connection,false,unsafeBoundary);
        } catch (RuntimeException unavailable) {
            return null;
        }
    }
    private static final class SplitOwner {
        final int session;
        final InputConnection connection;
        final java.util.function.BooleanSupplier target, clipboard;
        final boolean phrase;
        private static final class History {
            BooleanSupplier stable = () -> true;
            BooleanSupplier completion = () -> true;
            boolean waitingForFirst = true;
        }
        private final History history;

        void confirmRevision() {
            history.stable = EditorActions.unchangedField(target);
        }

        SplitOwner(SplitOwner original, BooleanSupplier check, boolean phrase) {
            this.phrase = phrase;
            this.session = original.session;
            this.connection = original.connection;
            this.target = original.target;
            this.clipboard = check;
            this.history = original.history;
        }

        SplitOwner(int session, InputConnection connection,
                   java.util.function.BooleanSupplier target, java.util.function.BooleanSupplier clipboard) {
            this.session = session;
            this.connection = connection;
            this.target = target;
            this.clipboard = clipboard;
            this.phrase = false;
            this.history = new History();
            confirmRevision();
        }

        boolean sourceCurrent() { return clipboard == null || clipboard.getAsBoolean(); }

        // A phrase can be retired during the final host reads. This last check
        // touches volatile fields only. Never repeat a policy or storage read here.
        boolean phraseCurrent() { return !phrase || sourceCurrent(); }
    }

    public Object bindClipboard(Object candidate, java.util.function.BooleanSupplier check) {
        if (!(candidate instanceof SplitOwner) || check == null) return null;
        SplitOwner owner = (SplitOwner) candidate;
        // Binding a history row must never replace the field that displayed it.
        return new SplitOwner(owner, check, false);
    }

    public Object bindPhrase(Object candidate, java.util.function.BooleanSupplier check) {
        if (!(candidate instanceof SplitOwner) || check == null) return null;
        return new SplitOwner((SplitOwner) candidate, check, true);
    }

    public Object splitOwner() {
        try {
            int session = inputSession;
            java.util.function.BooleanSupplier target = editorActions.captureTarget();
            SplitOwner owner = new SplitOwner(session, getCurrentInputConnection(), target, null);
            // Building the next view can reenter while the retiring button
            // is on the stack. Capturing its field is not a write.
            return splitFieldCurrent(owner) ? owner : null;
        } catch (RuntimeException unavailable) {
            return null;
        }
    }

    public boolean splitCurrent(Object candidate) {
        if (!(candidate instanceof SplitOwner)) return false;
        SplitOwner owner = (SplitOwner) candidate;
        // A panel can be replaced even if the field, text and caret are
        // unchanged. Check both sides of calls that can reenter the UI.
        return (personalPanel == null || personalPanel.actionCurrent())
                && splitFieldCurrent(owner)
                && (personalPanel == null || personalPanel.actionCurrent());
    }

    private boolean splitFieldCurrent(SplitOwner owner) {
        return owner.connection != null && owner.session == inputSession
                && owner.target.getAsBoolean() && !privateInput()
                && owner.connection == getCurrentInputConnection()
                && owner.session == inputSession && owner.target.getAsBoolean()
                && !preeditSelection.voiceComposition(inputSession)
                && owner.history.completion.getAsBoolean();
    }
    public SplitSelection.Snapshot snapshotSplit(Object candidate) {
        long mark = editorActions.readMark();
        if (!splitCurrent(candidate)) return null;
        SplitOwner owner = (SplitOwner) candidate;
        BooleanSupplier stable = owner.history.stable;
        if (!stable.getAsBoolean()) return null;
        SplitSelection.Snapshot snapshot = writableSnapshot(owner.connection);
        if (snapshot == null || !splitCurrent(owner) || hostReportsComposing() || !stable.getAsBoolean())
            return null;
        // SplitSelection sends this very snapshot back after checking the source.
        // Subsequent reads must not replace the first click's starting point.
        return owner.history.waitingForFirst
                ? new SplitSelection.Snapshot(snapshot.text, snapshot.start, snapshot.end, mark)
                : snapshot;
    }
    // Only SplitSelection can authorize removing a previously confirmed
    // token inside a newly formed cluster. Check every UTF-16 unit and both
    // endpoints without relaxing the ordinary editor snapshot policy.
    private boolean ownedTokenSelected(Object owner, InputConnection connection, String expected,
                                       int start, int end) {
        if (!splitCurrent(owner) || hostReportsComposing()) return false;
        ExtractedTextRequest request = new ExtractedTextRequest();
        request.hintMaxChars = 32770;
        request.hintMaxLines = 32769;
        request.flags = InputConnection.GET_TEXT_WITH_STYLES;
        ExtractedText result = connection.getExtractedText(request, 0);
        if (result == null || result.startOffset != 0 || result.partialStartOffset != -1
                || result.selectionStart != start || result.selectionEnd != end) return false;
        CharSequence actual = result.text;
        return actual != null && actual.length() == expected.length()
                && !EditorActions.hasComposition(actual) && expected.equals(actual.toString())
                && splitCurrent(owner) && !hostReportsComposing();
    }

    // Close our successfully started batch on its captured connection even when ownership changes.
    // Cleanup is attempted once; it does not confirm, retry, or roll back the text operation.
    public boolean replaceSplit(Object candidate, SplitSelection.Snapshot before, int start, int end,
                                String value, int caretAfter) {
        if (!splitCurrent(candidate) || before == null || before.text == null || value == null
                || start < 0 || end < start || end > before.text.length()
                || before.start != before.end || before.text.length() > 32768
                || value.length() > 32768 - before.text.length()
                || !EditorActions.validUtf16(value)) return false;
        boolean removing = value.isEmpty();
        if (removing) {
            if (!before.claimRemoval(start, end, caretAfter)) return false;
        } else if (start != before.start || end != start || caretAfter != start + value.length()) {
            return false;
        }
        // A token may combine with the preceding letter. Its end and any
        // restored caret must still be legal after the proposed operation.
        String edited = before.text.substring(0, start) + value + before.text.substring(end);
        if (!EditorActions.validUtf16(edited) || caretAfter < 0 || caretAfter > edited.length())
            return false;
        int committedCaret = start + value.length();
        GraphemeMap boundary = new GraphemeMap(edited);
        if (caretAfter < committedCaret || !boundary.isBoundary(committedCaret)
                || !boundary.isBoundary(caretAfter)) return false;
        boolean joined = false;
        if (removing) {
            boundary = new GraphemeMap(before.text);
            if (!boundary.available()) return false;
            joined = !boundary.isBoundary(start) || !boundary.isBoundary(end);
        }
        InputConnection connection = ((SplitOwner)candidate).connection;
        BooleanSupplier original = editorActions.trackReplacement(before.start, before.end);
        SplitOwner owner = (SplitOwner) candidate;
        // Once a result exists its own observer allows a compatible delayed echo.
        BooleanSupplier first = !owner.history.waitingForFirst ? () -> true
                : () -> editorActions.unchangedSinceRead(before.readMark, before.start, before.end);
        if (!first.getAsBoolean()) return false;
        EditorActions.LocalWrite local = EditorActions.localWrite(owner.target);
        if (local != null) {
            // Check the exact owned span on the view thread, without publishing
            // a temporary selection inside a cluster. No external retry.
            long selection = emojiSelectionRevision;
            if (!owner.history.stable.getAsBoolean()) return false;
            boolean applied = local.replace(before.text, before.start, before.end, start, end, value, caretAfter,
                    () -> owner.sourceCurrent() && splitCurrent(owner) && original.getAsBoolean()
                            && selection == emojiSelectionRevision && !hostReportsComposing()
                            && owner.history.stable.getAsBoolean() && first.getAsBoolean()
                            && owner.phraseCurrent());
            if (applied) {
                owner.history.waitingForFirst = false;
                owner.confirmRevision();
            }
            return applied;
        }
        if (!connection.beginBatchEdit()) return false;
        boolean closed;
        BooleanSupplier rangeOrigin = () -> true;
        try {
            // A batch defers notifications; the host can still change its text or selection.
            if (!SplitSelection.Snapshot.matches(snapshotSplit(candidate), before.text, before.start, before.end)
                    || !EditorActions.matchesReplacement(connection, before.text, before.start, before.end,
                            () -> splitCurrent(candidate) && original.getAsBoolean() && !hostReportsComposing()))
                return false;
            // Only withdrawal needs to select a range. A redundant
            // setSelection on insertion could overwrite a user's new caret.
            if (removing && owner.clipboard != null
                    && (!owner.sourceCurrent() || !splitCurrent(owner) || !original.getAsBoolean()
                    || !SplitSelection.Snapshot.matches(snapshotSplit(owner), before.text, before.start, before.end)
                    || !EditorActions.matchesReplacement(connection, before.text, before.start, before.end,
                            () -> splitCurrent(owner) && original.getAsBoolean() && !hostReportsComposing())))
                return false;
            // Check the original caret again before temporarily selecting a
            // token. An expanded range could be overwritten by setSelection.
            if (removing && (!SplitSelection.Snapshot.matches(snapshotSplit(owner),
                    before.text, before.start, before.end) || !original.getAsBoolean())) return false;
            // The previous result was checked up to this point. Retire its
            // watch before publishing a selection for this operation.
            if (!owner.history.completion.getAsBoolean()) return false;
            // Insertion has no selection step. Its prior receipt must remain
            // live through the last host read, up to the new commit.
            if (removing) owner.history.completion = () -> true;
            final BooleanSupplier selected;
            if (removing) {
                BooleanSupplier range = editorActions.trackReplacement(start, end);
                BooleanSupplier origin = EditorActions.selectionOrigin(owner.target, before.start);
                rangeOrigin = origin;
                selected = () -> range.getAsBoolean() && origin.getAsBoolean();
            } else selected = original;
            if ((removing && !connection.setSelection(start, end))
                    || !splitCurrent(candidate) || !selected.getAsBoolean()
                    || !(joined ? ownedTokenSelected(candidate, connection, before.text, start, end)
                               : SplitSelection.Snapshot.matches(snapshotSplit(candidate), before.text, start, end))
                    || !EditorActions.matchesReplacement(connection, before.text, start, end,
                            () -> splitCurrent(candidate) && selected.getAsBoolean() && !hostReportsComposing()))
                return false;
            long selection = emojiSelectionRevision;
            BooleanSupplier receipt = owner.history.completion;
            BooleanSupplier compatible = () -> selection == emojiSelectionRevision
                    || (!removing && owner.history.completion == receipt
                    && EditorActions.confirmsInsertion(receipt, before.start));
            if (!owner.sourceCurrent() || !splitCurrent(candidate)
                    || !selected.getAsBoolean() || !compatible.getAsBoolean()
                    || hostReportsComposing()) return false;
            if (owner.clipboard != null
                    && (!(joined ? ownedTokenSelected(owner, connection, before.text, start, end)
                               : SplitSelection.Snapshot.matches(snapshotSplit(owner), before.text, start, end))
                    || !EditorActions.matchesReplacement(connection, before.text, start, end,
                            () -> splitCurrent(owner) && selected.getAsBoolean()
                                    && compatible.getAsBoolean() && !hostReportsComposing())))
                return false;
            // Independent slices can agree while the live range has expanded.
            // Require the full text and ordered endpoints in the same reply.
            if (!(joined ? ownedTokenSelected(owner, connection, before.text, start, end)
                    : SplitSelection.Snapshot.matches(snapshotSplit(owner), before.text, start, end))
                    || !selected.getAsBoolean() || !compatible.getAsBoolean()
                    || owner.history.completion != receipt || !receipt.getAsBoolean()
                    || !first.getAsBoolean() || !owner.phraseCurrent()) return false;
            owner.history.waitingForFirst = false;
            // A positive offset is relative to the end of the inserted text minus one.
            // When withdrawing an earlier block, keep later blocks to the left of
            // the caret in this same edit. Never overwrite a new caret in a second
            // request. SplitSelection checks the final text and both endpoints.
            int cursor = 1 + (caretAfter - committedCaret);
            owner.history.completion = removing
                    ? EditorActions.watchResult(owner.target, before.start, start, end, before.start, caretAfter)
                    : EditorActions.watchInsertion(owner.target, receipt, before.start, caretAfter);
            if (!connection.commitText(value, cursor) || !splitCurrent(candidate)
                    || !rangeOrigin.getAsBoolean()) return false;
        } finally {
            closed = connection.endBatchEdit();
        }
        // A conflicting transition can arrive during dispatch or batch close.
        // The edit may have landed. Stop the chain without a retry or rollback.
        if (!closed || !splitCurrent(candidate) || !rangeOrigin.getAsBoolean()) return false;
        if (caretAfter == committedCaret) return true;

        // Some editors echo the requested position in the first snapshot even
        // though the user has already moved. Cross-check the surrounding text
        // independently, without another selection request or edit.
        BooleanSupplier stationary = editorActions.trackReplacement(caretAfter, caretAfter);
        return SplitSelection.Snapshot.matches(snapshotSplit(candidate), edited, caretAfter, caretAfter)
                && EditorActions.matchesReplacement(connection, edited, caretAfter, caretAfter,
                        () -> splitCurrent(owner) && stationary.getAsBoolean() && !hostReportsComposing())
                && stationary.getAsBoolean() && rangeOrigin.getAsBoolean();
    }
    private void stopClipboard(){
        ClipboardManager.OnPrimaryClipChangedListener old=clipboardListener;ClipboardManager manager=clipboardManager;
        clipboardRegistration=null;clipboardListener=null;clipboardListening=false; // invalidate queued callbacks before unregistering
        if(old!=null&&manager!=null)try{manager.removePrimaryClipChangedListener(old);}catch(RuntimeException unavailable){clipboardUnregisterUncertain=true;/* Old callback remains inert. */}
    }
    private void syncClipboard(){
        boolean enabled=clipboardManager!=null&&isInputViewShown()&&!privateInput()&&getSharedPreferences("clipboard",0).getBoolean("enabled",false);
        if(!enabled){stopClipboard();return;}if(clipboardListening)return;if(clipboardUnregisterUncertain){toast("剪贴板监听暂不可用，历史未自动记录");return;}
        ClipboardManager manager=clipboardManager;Object ticket=new Object();int session=inputSession;clipboardRegistration=ticket;
        java.lang.ref.WeakReference<WangshuIme> owner=new java.lang.ref.WeakReference<>(this);
        java.lang.ref.WeakReference<ClipboardManager> managerRef=new java.lang.ref.WeakReference<>(manager);
        ClipboardManager.OnPrimaryClipChangedListener listener=()->{
            WangshuIme live=owner.get();ClipboardManager source=managerRef.get();if(live==null||source==null)return;
            if(live.clipboardRegistration!=ticket||!live.clipboardListening||live.inputSession!=session||live.clipboardManager!=source)return;
            try{if(!live.isInputViewShown()||live.privateInput()||!live.getSharedPreferences("clipboard",0).getBoolean("enabled",false))return;}catch(RuntimeException unavailable){return;}
            live.clipboardChanged();
        };clipboardListener=listener;
        try{manager.addPrimaryClipChangedListener(listener);
            if(clipboardRegistration==ticket&&clipboardListener==listener&&inputSession==session)clipboardListening=true;
            else try{manager.removePrimaryClipChangedListener(listener);}catch(RuntimeException unavailable){clipboardUnregisterUncertain=true;/* Invalid identity remains inert. */}
        }catch(RuntimeException unavailable){
            if(clipboardRegistration==ticket){clipboardRegistration=null;clipboardListener=null;clipboardListening=false;toast("剪贴板监听暂不可用，历史未自动记录");}
            try{manager.removePrimaryClipChangedListener(listener);}catch(RuntimeException ignored){clipboardUnregisterUncertain=true;/* Invalid identity remains inert. */}
        }
    }
    private void clipboardChanged(){if(privateInput()){suppressClipboardUntilChange=true;return;}suppressClipboardUntilChange=false;lastClipboardText=null;captureClipboard(false);}
    private boolean clipboardCaptureCurrent(boolean requested,int session,ClipboardManager manager,Object ticket,Object listener){if(manager==null||manager!=clipboardManager||session!=inputSession||suppressClipboardUntilChange)return false;if(!requested&&(!clipboardListening||ticket==null||listener==null||ticket!=clipboardRegistration||listener!=clipboardListener))return false;if(!isInputViewShown()||!getSharedPreferences("clipboard",0).getBoolean("enabled",false)||privateInput()||!AppPreferences.writable(this))return false;return session==inputSession&&manager==clipboardManager&&!suppressClipboardUntilChange&&(requested||(clipboardListening&&ticket==clipboardRegistration&&listener==clipboardListener));}
    private void captureClipboard(boolean userRequested) {
        int session = inputSession;
        ClipboardManager manager = clipboardManager;
        Object ticket = clipboardRegistration, listener = clipboardListener;
        try {
            if (!clipboardCaptureCurrent(userRequested, session, manager, ticket, listener)) return;
            ClipboardStore store = ClipboardStore.get(this);
            if (!clipboardCaptureCurrent(userRequested, session, manager, ticket, listener)) return;
            android.content.ClipData clip = manager.getPrimaryClip();
            if (!clipboardCaptureCurrent(userRequested, session, manager, ticket, listener)) return;
            String value = ClipboardStore.allowedText(clip, true, false);
            int reviewedDays = getSharedPreferences("clipboard", 0).getInt("days", 7);
            if (!clipboardCaptureCurrent(userRequested, session, manager, ticket, listener)) return;
            if (value == null || value.equals(lastClipboardText)) return;
            boolean stored = AppPreferences.withClipboardPolicy(this, true, days -> {
                // The final session check above can reenter settings. Never prune
                // with an old window or silently retry a stale capture.
                if (days != reviewedDays) throw new java.io.IOException("剪贴板期限已改变");
                return store.add(value, System.currentTimeMillis(), days);
            });
            if (stored) {
                if (clipboardCaptureCurrent(userRequested, session, manager, ticket, listener)) {
                    lastClipboardText = value;
                    if (phrasesOpen) rebuild();
                }
            } else if (phrasesOpen) toast("历史已满且全部置顶，请先取消置顶或删除一条");
        } catch (ClipboardStore.UnconfirmedSaveException blocked) {
            if (!clipboardPausedWarned) {
                clipboardPausedWarned = true;
                toast(blocked.getMessage());
            }
        } catch (Exception ignored) {
            // Unavailable clipboard: no reset, logging of contents or automatic retry.
        }
    }
    // Keyboard helpers may append punctuation/text only if the original scope
    // survived selection. chooseBound itself reports the established insertion.
    private boolean choose(int index){
        // A retired local connection never supplies a stable per-key clock.
        // Remove its preedit before the first ownership query. Do not run
        // cleanup inside a nested confirmation of a successful write.
        if (!pendingCommitInFlight && !candidateChoiceInFlight && !inputEntryInFlight
                && preeditField != null && !preeditField.preeditCurrent.getAsBoolean()) {
            discardPreedit();
            refresh();
            return false;
        }
        long position = preeditSelection.writeRevision();
        long generation=shownGeneration;int session=inputSession,modes=candidateModes();String raw=buffer.toString();
        try{
            InputConnection owner=getCurrentInputConnection();
            if(generation!=shownGeneration||!candidateContinuationCurrent(owner,session,modes,raw)||generation!=shownGeneration)return false;
            if (position != preeditSelection.writeRevision()) return false;
            return chooseBound(index,generation)&&candidateContinuationCurrent(owner,session,modes,"");
        }catch(RuntimeException unavailable){return false;}
    }
    private boolean candidateContinuationCurrent(InputConnection owner,int session,int modes,String pending){
        if(owner==null||session!=inputSession||modes!=candidateModes()||!pending.equals(buffer.toString()))return false;
        InputConnection now=getCurrentInputConnection();
        return now==owner&&session==inputSession&&modes==candidateModes()&&pending.equals(buffer.toString());
    }
    private boolean candidateChoiceInFlight;
    private static final class CandidateClick {
        final long generation,personalRevision,learningRevision;final int session,page,modes;
        final String raw;final String[] rows,values;final Set<FuzzyPinyin.Pair> rules;
        final boolean alias,fuzzy,dictionaryReady;final InputConnection owner;
        final TextWrite entry;
        final EntryField field;
        CandidateClick(WangshuIme host,long requestedGeneration,TextWrite origin){
            field=host.preeditField;
            generation=requestedGeneration;session=host.shownSession;page=host.shownPage;modes=host.shownModes;
            raw=host.shownInput;rows=host.current;values=rows.clone();personalRevision=host.shownRevision;learningRevision=host.shownLearningRevision;
            rules=host.shownRules==null?null:new HashSet<>(host.shownRules);alias=raw.startsWith("\\");fuzzy=host.shownFuzzy;dictionaryReady=host.shownDictionaryReady;
            // Capture the editor last; any synchronous transition is detected
            // against the already-owned display fields before using this owner.
            entry=origin==null?new TextWrite(host):origin;
            owner=entry.owner;
        }
    }
    private boolean candidateClickFields(CandidateClick selected,boolean committed){
        return selected.dictionaryReady&&shownDictionaryReady&&selected.generation==shownGeneration&&selected.session==shownSession&&selected.session==inputSession
            &&selected.page==shownPage&&page==(committed?0:selected.page)&&selected.modes==shownModes&&selected.modes==candidateModes()
            &&selected.raw.equals(shownInput)&&(committed?buffer.length()==0:selected.raw.equals(buffer.toString()))
            &&selected.rows==current&&Arrays.equals(selected.values,current)&&selected.personalRevision==shownRevision&&selected.learningRevision==shownLearningRevision
            &&selected.fuzzy==shownFuzzy&&selected.rules!=null&&selected.rules.equals(shownRules);
    }
    private boolean candidateClickCurrent(CandidateClick selected){
        if(selected.owner==null||selected.owner!=preeditOwner||selected.field==null||selected.field.unsafeBoundary
                ||!candidateClickFields(selected,false))return false;
        InputConnection now=getCurrentInputConnection();
        if(selected.session!=inputSession||selected.field!=preeditField)return false;
        EditorInfo live=getCurrentInputEditorInfo();
        return !cursorWatch.retireChangedPreedit(selected.field,live,now)
                &&now==selected.owner&&selected.field.matches(live)
                &&selected.field==preeditField&&now==preeditOwner&&candidateClickFields(selected,false);
    }
    private boolean candidateAfterCommitCurrent(CandidateClick selected){
        if(selected.owner==null||!candidateClickFields(selected,true))return false;
        InputConnection now=getCurrentInputConnection();
        return now==selected.owner&&selected.field!=null&&selected.field.matches(getCurrentInputEditorInfo())
                &&candidateClickFields(selected,true);
    }
    private boolean rejectCandidateClick(){refresh();toast("候选或输入位置已改变，请重新选择；未自动重试");return false;}
    private boolean chooseBound(int index,long generation){return chooseBoundFromEntry(index,generation,null);}
    private boolean chooseBoundFromEntry(int index,long generation,TextWrite origin){
        if(candidateChoiceInFlight||pendingCommitInFlight||(inputEntryInFlight&&origin==null)||(origin!=null&&(!inputEntryInFlight||origin!=inputEntry))){toast("上一次候选确认尚未结束，请稍候核对");return false;}
        candidateChoiceInFlight=true;
        try{return chooseBoundOwned(index,generation,origin);}
        catch(RuntimeException unavailable){toast("候选状态暂不可核对，请重新选择；未自动重试");return false;}
        finally{candidateChoiceInFlight=false;}
    }
    private boolean chooseBoundOwned(int index,long generation,TextWrite origin){
        if(!candidatesReady())return false;
        if(origin!=null&&!textWriteCurrent(origin,origin.raw))return false;
        // These snapshots belong to this page. Capture them before any host call
        // in CandidateClick, and never infer the source from a visible label.
        final Map<String, PersonalStore.PinyinOrigin> sources = candidatePersonal;
        final String[] ranked = candidateLearned;
        final CandidateClick selected=new CandidateClick(this,generation,origin);
        if(origin!=null&&(selected.session!=origin.session||selected.modes!=origin.modes||!selected.raw.equals(origin.raw)))return false;
        if(!candidateClickCurrent(selected))return rejectCandidateClick();
        if(index<0||index>=selected.values.length/2){
            if(index!=0||selected.values.length!=0||selected.raw.isEmpty())return false;
        }
        if(!selected.alias){
            long personal=personalRevision();if(!candidateClickCurrent(selected)||personal!=selected.personalRevision)return rejectCandidateClick();
            long learning=learningRevision();if(!candidateClickCurrent(selected)||learning!=selected.learningRevision)return rejectCandidateClick();
            Set<FuzzyPinyin.Pair> rules=FuzzySettingsActivity.enabledPairs(this);if(!candidateClickCurrent(selected)||!selected.rules.equals(rules))return rejectCandidateClick();
        }
        if(selected.values.length==0){boolean accepted=commitCandidate(selected,MixedComposition.raw(selected.raw));refreshAfterCandidate(accepted);return accepted;}
        final String value=selected.values[index*2],raw=selected.raw;
        // A ranked or pinned exact match is independent of a same-text shortcut.
        // Without a known source, still commit but do not create a second copy.
        boolean record = !selected.fuzzy && !selected.alias && !MixedComposition.present(selected.raw)
                && sources != null && ranked != null
                && (sources.get(value) != PersonalStore.PinyinOrigin.SHORTCUT || Arrays.asList(ranked).contains(value));
        if(record){boolean privateScope=privateInput();if(!candidateClickCurrent(selected))return rejectCandidateClick();record=LearningStore.mayLearn(this,privateScope);if(!candidateClickCurrent(selected))return rejectCandidateClick();}
        SplitSelection.Snapshot before=record?snapshot():null;
        if(!candidateClickCurrent(selected))return rejectCandidateClick();
        boolean accepted=commitCandidate(selected,value);
        if(record&&accepted){
            try{
                if(candidateAfterCommitCurrent(selected)){
                    boolean privateScope=privateInput();
                    boolean eligible=candidateAfterCommitCurrent(selected)&&LearningStore.mayLearn(this,privateScope);
                    if(eligible&&candidateAfterCommitCurrent(selected)){
                        SplitSelection.Snapshot after=snapshot();
                        if(candidateAfterCommitCurrent(selected)&&verifiedCandidateInsertion(before,after,raw,value)){
                            privateScope=privateInput();
                            eligible=candidateAfterCommitCurrent(selected)&&LearningStore.mayLearn(this,privateScope);
                            if(eligible&&candidateAfterCommitCurrent(selected)){
                                LearningStore store=LearningStore.get(this);
                                if(candidateAfterCommitCurrent(selected)){
                                    LearningStore.Completion completion=learningCompletion(selected.session,false);
                                    if(candidateAfterCommitCurrent(selected)){
                                        privateScope=privateInput();
                                        eligible=candidateAfterCommitCurrent(selected)&&LearningStore.mayLearn(this,privateScope);
                                        if(eligible&&candidateAfterCommitCurrent(selected))store.enqueueAutomatic(raw,value,System.currentTimeMillis(),completion);
                                    }
                                }
                            }
                        }
                    }
                }
            }catch(java.io.IOException|RuntimeException failure){if(!learningWriteWarned){learningWriteWarned=true;try{toast("文字已输入，个人排序未确认保存");}catch(RuntimeException unavailable){/* Presentation cannot undo a confirmed insertion. */}}}
        }
        refreshAfterCandidate(accepted);return accepted;
    }
    private void refreshAfterCandidate(boolean accepted){
        try{refresh();if(accepted&&phraseAssociation!=null)phraseAssociation.textEdited();}
        catch(RuntimeException unavailable){try{toast(accepted?"文字已输入，候选显示暂不可用":"候选显示暂不可用，请核对编辑器");}catch(RuntimeException ignored){/* Keep the already-established commit outcome. */}}
    }
    private boolean commitCandidate(CandidateClick selected,String value){
        if(pendingCommitInFlight){toast("上一次候选确认尚未结束，请稍候核对");return false;}
        pendingCommitInFlight=true;PendingTextCommit.Result result=PendingTextCommit.Result.STALE;
        try{
            if(candidateClickCurrent(selected)){
                if(beforeCaret!=null)beforeCaret.invalidate();
                if(candidateClickCurrent(selected)){
                    boolean voice=hasVoiceWork();
                    if(candidateClickCurrent(selected)){
                        if(voice)cancelVoice();
                        if(candidateClickCurrent(selected))result=PendingTextCommit.sendBound(new PendingTextCommit.BoundHost(){
                            public boolean current(){return candidateClickCurrent(selected);}
                            public boolean commit(String text){
                                bindEntrySuffix(selected.entry,text);
                                if(text.isEmpty())return true;
                                if(!pendingTargetMatches(selected.owner,selected.entry.notice,()->candidateClickFields(selected,false)))return false;
                                if(activeKeyTarget!=null&&(!activeKeyTarget.matches(selected.owner)
                                        ||!candidateClickFields(selected,false)))return false;
                                if (selected.entry.position != preeditSelection.writeRevision()
                                        || selected.entry.composition != preeditSelection.compositionRevision()) return false;
                                boolean accepted=insertEditorText(selected.owner,text);
                                if(selected.entry!=null)selected.entry.prefixAccepted=accepted;
                                return accepted;
                            }
                            public boolean clearPendingIfCurrent(){
                                if(!candidateClickCurrent(selected))return false;
                                // No external call between the final ownership check
                                // and these local changes to our pending composition.
                                preeditOwner=null;preeditField=null;preeditSnapshot=null;buffer.setLength(0);page=0;return true;
                            }
                        },value);
                    }
                }
            }
        }catch(RuntimeException uncertain){result=PendingTextCommit.Result.UNCERTAIN;}
        finally{pendingCommitInFlight=false;}
        retireAcceptedEntry(selected.entry,result);
        if(result!=PendingTextCommit.Result.ACCEPTED){toast(result==PendingTextCommit.Result.REJECTED && buffer.length()>0?"编辑器未接受文字，待输入内容已保留":"输入状态或结果未确认，请核对编辑器；未自动重试");refresh();return false;}
        return true;
    }
    static boolean verifiedCandidateInsertion(SplitSelection.Snapshot before,SplitSelection.Snapshot after,String raw,String word){
        if(before==null||after==null||raw==null||word==null||after.start!=after.end)return false;
        int start=Math.min(before.start,before.end),end=Math.max(before.start,before.end);
        if(start<0||end>before.text.length())return false;
        String expected=before.text.substring(0,start)+word+before.text.substring(end);
        return after.text.equals(expected)&&after.start==start+word.length();
    }
    private void bindCandidateOptions(Button button,int index){long generation=shownGeneration;button.setOnLongClickListener(view->{showCandidateOptions(button,index,generation);return true;});}
    /** A menu can outlive its displayed word; never mutate a stale or unreadable personal snapshot. */
    private boolean candidateOptionsCurrent(long generation,String raw){
        try{return generation==shownGeneration&&shownSession==inputSession&&shownPage==page&&shownModes==candidateModes()&&raw.equals(shownInput)&&shownInput.equals(buffer.toString())&&shownRevision>=0&&shownLearningRevision>=0&&shownRevision==personalRevision()&&shownLearningRevision==learningRevision()&&shownRules!=null&&shownRules.equals(FuzzySettingsActivity.enabledPairs(this));}
        catch(RuntimeException unavailable){return false;}
    }
    private boolean candidateOptionsOwner(InputConnection owner,int session){
        try{
            if(owner==null||owner!=preeditOwner||session!=inputSession||privateInput())return false;
            InputConnection active=getCurrentInputConnection();
            return active==owner&&!privateInput()&&owner==preeditOwner&&session==inputSession;
        }catch(RuntimeException unavailable){return false;}
    }
    private void showCandidateOptions(View anchor,int index,long generation){
        final InputConnection owner=preeditOwner;
        final int session=inputSession;
        if(!candidateOptionsOwner(owner,session)||generation!=shownGeneration||buffer.length()==0||
                MixedComposition.present(buffer.toString())||buffer.charAt(0)=='\\'||index<0||index*2>=current.length)return;
        final String raw=shownInput,word=current[index*2];
        final long personalVersion=shownRevision,learningVersion=shownLearningRevision;
        if(!candidateOptionsCurrent(generation,raw)||!candidateOptionsOwner(owner,session)||
                generation!=shownGeneration){toast("候选已更新或暂不可核对，请重新选择");return;}
        final boolean pinned;
        try{pinned=LearningStore.get(this).pinned(raw,word);}
        catch(java.io.IOException|RuntimeException unavailable){toast("个人排序暂不可核对，未打开候选菜单");return;}
        if(!candidateOptionsCurrent(generation,raw)||!candidateOptionsOwner(owner,session)||
                generation!=shownGeneration){toast("候选已更新或暂不可核对，请重新选择");return;}
        PopupMenu menu=new PopupMenu(this,anchor);
        menu.getMenu().add(0,1,0,pinned?"取消固定此候选":"固定到此拼音前面");
        menu.getMenu().add(0,2,1,"忘记此词的个人权重");
        menu.getMenu().add(0,3,2,"记入个人词库");
        menu.getMenu().add(0,4,3,LearningStore.paused()?"结束临时不学习":"临时不学习");
        menu.setOnMenuItemClickListener(item->{
            if(!candidateOptionsOwner(owner,session)){toast("输入位置已改变，未保存");return true;}
            int command=item.getItemId();
            if(command!=4&&!candidateOptionsCurrent(generation,raw)){
                toast("候选已更新或暂不可核对，请重新选择");
                return true;
            }
            try{
                if(command==4)LearningStore.pause(!LearningStore.paused());
                else if(command==3){
                    PersonalStore store=PersonalStore.get(this);
                    if(!candidateOptionsOwner(owner,session)||generation!=shownGeneration)return true;
                    store.putWordAtRevision(personalVersion,raw,word);
                }else{
                    LearningStore store=LearningStore.get(this);
                    if(!candidateOptionsOwner(owner,session)||generation!=shownGeneration)return true;
                    LearningStore.Action action=command==2?LearningStore.Action.FORGET:
                            pinned?LearningStore.Action.UNPIN:LearningStore.Action.PIN;
                    if(store.enqueueManualAtRevision(action,learningVersion,raw,word,System.currentTimeMillis(),
                            learningCompletion(session,true)))toast("正在保存个人排序…");
                }
                clearCandidatePages();
                refresh();
            }catch(PersonalStore.StaleDataException changed){
                toast("个人词库已变化，请重新选择");
            }catch(java.io.IOException|IllegalArgumentException unsupported){
                toast("此候选未保存；自动排序词最多64字，手动词条最多200字");
            }
            return true;
        });
        menu.show();
    }
    private boolean inputEntryInFlight;
    private TextWrite inputEntry;
    private boolean chooseEntry(TextWrite selected){
        return selected==inputEntry&&chooseBoundFromEntry(0,selected.generation,selected)&&textWriteCurrent(selected,"");
    }
    private boolean finishEntry(TextWrite selected){
        if(selected!=inputEntry||!textWriteCurrent(selected,selected.raw))return false;
        if(selected.raw.isEmpty()){
            if(!prepareTextWrite(selected,false))return false;
        }else{
            PendingTextCommit.Result result=writeBound(selected,MixedComposition.raw(selected.raw),true);
            retireAcceptedEntry(selected,result);
            if(result!=PendingTextCommit.Result.ACCEPTED){textWriteWarning(result);return false;}
        }
        page=0;refreshAfterCandidate(!selected.raw.isEmpty());
        return textWriteCurrent(selected,"");
    }
    private void commitEntry(TextWrite selected,String value){
        if(!inputEntryInFlight||inputEntry==null||selected.owner!=inputEntry.owner||selected.session!=inputEntry.session||selected.modes!=inputEntry.modes)return;
        if(!textWriteCurrent(selected,selected.raw))return;
        boolean hadUndo=beforeCaret!=null&&beforeCaret.hasUndo();
        boolean continuing=!inputEntry.raw.isEmpty();
        PendingTextCommit.Result result=writeBound(selected,value,false);
        if(result!=PendingTextCommit.Result.ACCEPTED){
            // A host can refuse even after receiving the text. Only a key
            // rejected before dispatch may be offered for manual review.
            if(result==PendingTextCommit.Result.REJECTED&&!selected.insertionAttempted&&cursorWatch.awaitingEvidence()
                    &&!continuing&&!password&&(english||numbers)&&!math&&!phrasesOpen&&!editing
                    &&voiceField!=null&&selected.session==inputSession
                    &&(voiceField.type&(InputType.TYPE_MASK_CLASS|InputType.TYPE_MASK_VARIATION))==InputType.TYPE_CLASS_TEXT
                    &&cursorWatch.stage(selected.owner,value,selected.position,selected.composition)){
                refreshAfterCandidate(false);
                return;
            }
            if(continuing&&result==PendingTextCommit.Result.REJECTED){
                try{toast("后续字符未获确认，请核对正文，避免重复输入");}
                catch(RuntimeException ignored){/* Never replay a rejected suffix. */}
                refreshAfterCandidate(false);
            }else textWriteWarning(result);
            return;
        }
        if(hadUndo)refreshAfterCandidate(true);
        else if(phraseAssociation!=null)phraseAssociation.textEdited();
    }
    private void startLocalCommand(){
        if(inputEntryInFlight||pendingCommitInFlight||candidateChoiceInFlight)return;
        inputEntryInFlight=true;
        try{
            TextWrite selected=new TextWrite(this);
            if(selected.owner==null||!prepareTextWrite(selected,true))return;
            discardPreedit();
            math=false;
            buffer.append('\\');
            updateEntryComposition(new TextWrite(selected,buffer.toString(),candidateModes()));rebuild();
        }finally{inputEntryInFlight=false;}
    }
    private void updateEntryComposition(TextWrite selected){
        // The candidate strip owns preedit until the user confirms it.
        if(!textWriteCurrent(selected,selected.raw))return;
        if(preeditOwner==null){
            preeditSelection.stopOpeningRequest();
            EntryField field=new EntryField(getCurrentInputEditorInfo());
            if(!textWriteCurrent(selected,selected.raw)||preeditOwner!=null)return;
            boolean[] unsafeBoundary={false};
            SplitSelection.Snapshot expected=snapshotFrom(selected.owner,unsafeBoundary);
            field.unsafeBoundary=unsafeBoundary[0];
            if(!textWriteCurrent(selected,selected.raw)||preeditOwner!=null)return;
            // A local preedit can start before the deferred view subscription.
            // Retain only its ordered offsets if a full snapshot is unavailable.
            if(expected==null&&!field.unsafeBoundary&&cursorWatch.earlySession==inputSession
                    &&cursorWatch.earlyOwner.get()==selected.owner&&preeditSelection.needsOpeningPosition()){
                cursorWatch.sampleWindow(cursorWatch.generation,selected.session,voiceField,selected.owner,selected.raw);
                if(!textWriteCurrent(selected,selected.raw)||preeditOwner!=null)return;
            }
            field.preeditCurrent = preeditSelection.holdPreedit(
                    expected == null ? -1 : expected.start, expected == null ? -1 : expected.end);
            preeditSnapshot=expected;
            preeditField=field;
            preeditOwner=selected.owner;
        }
        refreshAfterCandidate(false);
    }
    private boolean insertEditorText(InputConnection owner,String text){
        // Even without a text snapshot an announced composing range is
        // meaningful. commitText would replace that range, not just insert.
        if (hostReportsComposing()) return false;
        // An unresolved rebind must not silently become an ordinary
        // editor. No host call after the key's final ownership check.
        if (!password && positionSession != inputSession) return false;
        if (cursorWatch.checkingPosition || cursorWatch.holding() || (buffer.length() == 0 && preeditSelection.earlierReport())) return false;
        String local = typingConnectionId;
        PreeditSelection.Insertion insertion=preeditSelection.expect(text.length());
        boolean accepted=false;
        try {
            int session = inputSession;
            accepted = preeditSelection.publish(() -> VoiceEditChannel.type(local, text,
                    () -> owner.commitText(text, 1)));
            if (accepted) cursorWatch.accepted(session,owner,text.length());
            return accepted;
        }
        finally{if(!accepted)preeditSelection.refused(insertion);}
    }
    private boolean pendingTargetMatches(InputConnection owner,long gestureNotice,BooleanSupplier localBinding){
        SplitSelection.Snapshot expected=preeditSnapshot;
        EntryField field=preeditField;
        // Check the original preedit only before dispatch. Our own accepted
        // write changes the same field and must still allow local cleanup.
        if (field != null && !field.preeditCurrent.getAsBoolean()) {
            if (owner == preeditOwner && field == preeditField && expected == preeditSnapshot
                    && localBinding.getAsBoolean() && field == preeditField) discardPreedit();
            return false;
        }
        if(field!=null&&(field.unsafeBoundary||!field.matches(getCurrentInputEditorInfo())))return false;
        if (expected != null && cursorWatch.awaitingPrefix()
                && !cursorWatch.confirmPosition(owner, null, gestureNotice)) return false;
        // Use a numeric receipt only if the same visible field provided
        // one. Do not read a new document to fill in a missing snapshot.
        if (expected == null) {
            if (cursorWatch.awaitingEvidence() || cursorWatch.knownOpening() || cursorWatch.earlySession == inputSession
                    || cursorWatch.receiptSession == inputSession) {
                // Keep the keyboard's preedit locally until the field supplies
                // evidence or changes. Never replay this rejected confirmation.
                return cursorWatch.confirmPosition(owner, null, gestureNotice)
                        && field == preeditField && localBinding.getAsBoolean();
            }
            if (preeditSelection.needsWindow() && !cursorWatch.confirmPosition(owner)) {
                if (field == preeditField && owner == preeditOwner && localBinding.getAsBoolean()
                        && field == preeditField) discardPreedit();
                return false;
            }
            return field == preeditField && localBinding.getAsBoolean();
        }
        long selection=emojiSelectionRevision;
        if(privateInput()||getCurrentInputConnection()!=owner||preeditOwner!=owner
                ||preeditSnapshot!=expected||selection!=emojiSelectionRevision||!localBinding.getAsBoolean())return false;
        // Keep the document read last. A scope or connection lookup can change the host.
        SplitSelection.Snapshot actual=writableSnapshot(owner);
        return (field==null||field.matches(getCurrentInputEditorInfo()))&&field==preeditField
                &&preeditOwner==owner&&preeditSnapshot==expected&&selection==emojiSelectionRevision
                &&sameVoiceSnapshot(expected,actual)&&localBinding.getAsBoolean();
    }
    // The host can reuse and mutate its EditorInfo. Copy the identifying fields.
    private static final class EntryField {
        final int id,type,options;
        final int actionId;
        final String field,app;
        final boolean present;
        boolean unsafeBoundary;
        boolean detached;
        java.util.function.BooleanSupplier preeditCurrent = () -> true;
        EntryField(EditorInfo info){
            present=info!=null;
            id=present?info.fieldId:0;
            actionId = present ? info.actionId : 0;
            type=present?info.inputType:0;
            options=present?info.imeOptions:0;
            field=present?info.fieldName:null;
            app=present?info.packageName:null;
        }
        boolean matches(EditorInfo info){ return matches(info,0); }
        boolean matches(EditorInfo info,int changedFlag){
            if(info==null)return !present;
            return present&&id==info.fieldId&&(type^changedFlag)==info.inputType&&options==info.imeOptions
                    && actionId == info.actionId
                    &&java.util.Objects.equals(field,info.fieldName)&&java.util.Objects.equals(app,info.packageName);
        }
    }
    private static final class TextWrite {
        final long generation;final int session,modes;final String raw;final InputConnection owner;
        final long composition, position, notice;
        java.util.function.BooleanSupplier suffixCurrent=()->true;
        SplitSelection.Snapshot prefixTarget;
        EntryField prefixField;
        boolean prefixAccepted, insertionAttempted;
        TextWrite(WangshuIme host){
            composition = host.preeditSelection.compositionRevision();
            position = host.preeditSelection.writeRevision();
            notice = host.preeditSelection.noticeRevision();
            generation=host.shownGeneration;session=host.inputSession;modes=host.candidateModes();raw=host.buffer.toString();
            // Ownership acquisition may reenter; fields above must precede it.
            owner=host.getCurrentInputConnection();
        }
        // Local continuation after a known append/clear: preserve provenance.
        TextWrite(TextWrite source,String pending,int currentModes){
            generation=source.generation;session=source.session;modes=currentModes;owner=source.owner;raw=pending;
            composition = source.composition;
            position = source.position;
            notice = source.notice;
            suffixCurrent=source.suffixCurrent;
        }
        TextWrite(TextWrite source,String pending){this(source,pending,source.modes);}
    }
    private boolean textWriteFields(TextWrite selected,String pending){
        return selected.session==inputSession&&selected.modes==candidateModes()&&pending.equals(buffer.toString())
                &&(preeditOwner==null||preeditOwner==selected.owner);
    }
    private boolean textWriteCurrent(TextWrite selected,String pending){
        if(!textWriteFields(selected,pending))return false;
        InputConnection now=getCurrentInputConnection();return now==selected.owner&&textWriteFields(selected,pending);
    }
    private boolean prepareTextWrite(TextWrite selected,boolean invalidateUndo){
        if (selected.session == inputSession && preeditField != null) {
            EntryField origin = preeditField;
            if (selected.owner != null && preeditOwner != null && selected.owner != preeditOwner) {
                // A bare inner action cannot edit or clear somebody else's
                // local text. A confirmed departure still ends the right
                // to confirm that text, even after the old owner returns.
                if (selected.raw.contentEquals(buffer) && selected.owner == getCurrentInputConnection()
                        && origin == preeditField) origin.detached = true;
                return false;
            }
            if (cursorWatch.retireChangedPreedit(origin,getCurrentInputEditorInfo(),selected.owner))return false;
        }
        if(!textWriteCurrent(selected,selected.raw))return false;
        if(invalidateUndo&&beforeCaret!=null)beforeCaret.invalidate();
        if(!textWriteCurrent(selected,selected.raw))return false;
        boolean voice=hasVoiceWork();if(!textWriteCurrent(selected,selected.raw))return false;
        if(voice)cancelVoice();return textWriteCurrent(selected,selected.raw);
    }
    // The first commit may clear preedit while its key still has work to do.
    // Keep the original text, selection and field only for that key's lifetime.
    private void bindEntrySuffix(TextWrite entry,String prefix){
        if(entry==null||entry.raw.isEmpty())return;
        SplitSelection.Snapshot before=preeditSnapshot;
        entry.prefixTarget=before;
        entry.prefixField=preeditField;
        if(!inputEntryInFlight)return;
        long movement=preeditSelection.externalRevision();
        EntryField initial=preeditField;
        String local=localEditConnectionId;
        BooleanSupplier receipt=VoiceEditChannel.observePrefix(typingConnectionId,prefix);
        BooleanSupplier bound=()->{
            if(initial==null||!initial.present||!textWriteCurrent(entry,""))return false;
            EditorInfo observed=getCurrentInputEditorInfo();
            if(!initial.matches(observed)||!java.util.Objects.equals(local,localEditConnectionId)
                    ||!java.util.Objects.equals(local,VoiceEditChannel.editConnection(observed))
                    ||hostReportsComposing())return false;
            return textWriteFields(entry,"")&&preeditSelection.externalRevision()==movement
                    &&entry.composition==preeditSelection.compositionRevision()
                    &&entry.position==preeditSelection.writeRevision()&&receipt.getAsBoolean();
        };
        entry.suffixCurrent=()->{
            if(!bound.getAsBoolean())return false;
            // Preserve the existing no-snapshot path without probing private text.
            if(before==null)return true;
            if(privateInput()||!bound.getAsBoolean())return false;
            SplitSelection.Snapshot after=writableSnapshot(entry.owner);
            boolean matches=prefix.isEmpty()?sameVoiceSnapshot(before,after)
                    :verifiedCandidateInsertion(before,after,entry.raw,prefix);
            if(!matches||!bound.getAsBoolean())return false;
            // The first read and ownership lookup can themselves change selection.
            SplitSelection.Snapshot latest=writableSnapshot(entry.owner);
            return sameVoiceSnapshot(after,latest)&&bound.getAsBoolean();
        };
    }
    // An editor can accept the prefix, then change connections before we clear
    // it. Retire only that exact preedit, never a new one with identical text.
    private void retireAcceptedEntry(TextWrite entry,PendingTextCommit.Result result){
        if(result!=PendingTextCommit.Result.STALE||entry==null||!entry.prefixAccepted||
                entry.session!=inputSession||entry.generation!=shownGeneration||
                entry.owner!=preeditOwner||entry.prefixField!=preeditField||
                entry.prefixTarget!=preeditSnapshot||
                !entry.raw.equals(buffer.toString()))return;
        preeditOwner=null;
        preeditField=null;
        preeditSnapshot=null;
        buffer.setLength(0);
        page=0;
        ++shownGeneration;
    }
    // The entry point owns pendingCommitInFlight for this whole operation.
    // No new owner is captured after cleanup, and a direct write never clears
    // the caller's pending composition as a side effect.
    private PendingTextCommit.Result writeBound(TextWrite selected,String value,boolean clearPending){
        if(selected.owner==null)return PendingTextCommit.Result.UNAVAILABLE;
        if(!prepareTextWrite(selected,true))return PendingTextCommit.Result.STALE;
        return PendingTextCommit.sendBound(new PendingTextCommit.BoundHost(){
            public boolean current(){return textWriteCurrent(selected,selected.raw);}
            public boolean commit(String text){
                if(clearPending)bindEntrySuffix(selected,text);
                if(text.isEmpty())return true;
                if(clearPending&&!selected.raw.isEmpty()&&!pendingTargetMatches(selected.owner,selected.notice,
                        ()->textWriteFields(selected,selected.raw)))return false;
                if(!clearPending&&!selected.suffixCurrent.getAsBoolean())return false;
                if (selected.raw.isEmpty() && (!cursorWatch.confirmPosition(selected.owner)
                        || !textWriteFields(selected, selected.raw))) return false;
                if(activeKeyTarget!=null&&(!activeKeyTarget.matches(selected.owner)
                        ||!textWriteFields(selected,selected.raw)))return false;
                if (selected.position != preeditSelection.writeRevision()
                        || selected.composition != preeditSelection.compositionRevision()) return false;
                selected.insertionAttempted=true;
                boolean accepted=insertEditorText(selected.owner,text);
                if(clearPending)selected.prefixAccepted=accepted;
                return accepted;
            }
            public boolean clearPendingIfCurrent(){
                if(!textWriteCurrent(selected,selected.raw))return false;
                if(clearPending){preeditOwner=null;preeditField=null;preeditSnapshot=null;buffer.setLength(0);page=0;}
                return true;
            }
        },value);
    }
    private void textWriteWarning(PendingTextCommit.Result result){
        try{toast(buffer.length()>0 && (result==PendingTextCommit.Result.REJECTED||result==PendingTextCommit.Result.UNAVAILABLE)?"编辑器未接受文字，待输入内容已保留":"输入状态或结果未确认，请核对编辑器；未自动重试");}catch(RuntimeException ignored){/* No replay because a warning failed. */}
        refreshAfterCandidate(false);
    }
    private boolean commitText(String value,boolean clearPending){
        if(pendingCommitInFlight||candidateChoiceInFlight||inputEntryInFlight)return false;
        pendingCommitInFlight=true;
        try{
            PendingTextCommit.Result result;boolean hadUndo=false;
            try{
                TextWrite selected=new TextWrite(this);
                if(textWriteCurrent(selected,selected.raw)){
                    hadUndo=!clearPending&&beforeCaret!=null&&beforeCaret.hasUndo();
                    result=writeBound(selected,value,clearPending);
                }else result=PendingTextCommit.Result.STALE;
            }catch(RuntimeException uncertain){result=PendingTextCommit.Result.UNCERTAIN;}
            if(result!=PendingTextCommit.Result.ACCEPTED){textWriteWarning(result);return false;}
            if(!clearPending&&hadUndo)refreshAfterCandidate(true);
            else if(!value.isEmpty()&&phraseAssociation!=null)phraseAssociation.textEdited();
            return true;
        }finally{pendingCommitInFlight=false;}
    }
    private boolean commit(String text){return commitText(text,false);}
    private boolean commitPending(String value){return commitText(value,true);}
    /** A rendered action carries its original editor to the actual write. */
    private boolean writeDisplayedAction(InputConnection owner,int session,SplitSelection.Snapshot expected,
                                         BooleanSupplier current,String value,int deleteBefore){
        if(owner==null||session!=inputSession||pendingCommitInFlight||candidateChoiceInFlight||inputEntryInFlight)return false;
        if(deleteBefore<0||(deleteBefore==0?value.isEmpty():expected==null||deleteBefore>expected.start))return false;
        pendingCommitInFlight=true;
        try{
            long selection=emojiSelectionRevision;
            long notice=preeditSelection.noticeRevision();
            long composition = preeditSelection.compositionRevision();
            TextWrite bound=new TextWrite(this);
            if(bound.owner!=owner||bound.session!=session||!current.getAsBoolean()||!textWriteCurrent(bound,bound.raw))return false;
            cancelBackspace();
            cancelHoldForOtherInput();
            if(!prepareTextWrite(bound,true)||!current.getAsBoolean()||!textWriteCurrent(bound,bound.raw)||
                    selection!=emojiSelectionRevision)return false;
            if(expected!=null&&!sameVoiceSnapshot(expected,connectionSnapshot(owner,true)))return false;
            if ((expected == null || cursorWatch.awaitingPrefix()) && !cursorWatch.confirmPosition(owner)) return false;
            if(!current.getAsBoolean()||!textWriteCurrent(bound,bound.raw)||selection!=emojiSelectionRevision)return false;
            // Eligibility and connection queries can change the same editor without a
            // selection callback. Keep the last document read next to the mutation.
            if(expected!=null){
                if(hostReportsComposing())return false;
                SplitSelection.Snapshot latest=connectionSnapshot(owner,true);
                if(hostReportsComposing()||!sameVoiceSnapshot(expected,latest)
                        ||!textWriteFields(bound,bound.raw)||selection!=emojiSelectionRevision
                        ||!preeditSelection.stableSelectionSince(notice,expected.start,expected.end))return false;
            }
            if (bound.position != preeditSelection.writeRevision()
                    || composition != preeditSelection.compositionRevision()) return false;
            if(deleteBefore>0)return owner.deleteSurroundingText(deleteBefore,0);
            if(!insertEditorText(owner,value))return false;
            try{
                if(phraseAssociation!=null&&textWriteCurrent(bound,bound.raw))phraseAssociation.textEdited();
            }catch(RuntimeException displayUnavailable){/* The editor already accepted the write. */}
            return true;
        }catch(RuntimeException uncertain){return false;}
        finally{pendingCommitInFlight=false;}
    }
    /** True permits the dependent mode/suffix operation in the original scope.
     * A false continuation never rolls back an already-confirmed raw insertion.
     */
    private boolean finishRaw(){
        if(pendingCommitInFlight||candidateChoiceInFlight||inputEntryInFlight)return false;
        pendingCommitInFlight=true;
        try{
            TextWrite selected=new TextWrite(this);
            if(!textWriteCurrent(selected,selected.raw)){textWriteWarning(PendingTextCommit.Result.STALE);return false;}
            if(selected.raw.isEmpty()){
                // Empty mode controls need no editor, and must not consume undo.
                if(!prepareTextWrite(selected,false)){textWriteWarning(PendingTextCommit.Result.STALE);return false;}
            }else{
                PendingTextCommit.Result result=writeBound(selected,MixedComposition.raw(selected.raw),true);
                if(result!=PendingTextCommit.Result.ACCEPTED){textWriteWarning(result);return false;}
            }
            page=0;refreshAfterCandidate(!selected.raw.isEmpty());
            // Retain the same owner/session/mode through refresh. A missing
            // owner is allowed only in the earlier empty, no-write branch.
            return textWriteCurrent(selected,"");
        }catch(RuntimeException uncertain){textWriteWarning(PendingTextCommit.Result.UNCERTAIN);return false;}
        finally{pendingCommitInFlight=false;}
    }
    private void space(){
        if(!english&&!password&&MixedComposition.active(buffer)){key(" ");return;}
        if(cursorWatch.holding()&&(english||numbers)&&!math&&buffer.length()==0){key(" ");return;}
        if(buffer.length()==0){commit(" ");return;}
        // A loading view has no selectable candidate yet. Confirming with Space
        // after the dictionary becomes ready must resolve the first candidate,
        // not treat that obsolete empty view as a genuine raw-text fallback.
        InputConnection owner=getCurrentInputConnection();int session=inputSession;String pending=buffer.toString();
        if(!shownDictionaryReady&&DataFiles.ready&&shownSession==session&&shownInput.equals(pending)&&shownModes==candidateModes()){
            refresh();
            if(owner!=getCurrentInputConnection()||session!=inputSession||!pending.equals(buffer.toString()))return;
        }
        choose(0);
    }
    private void backspace(){
        Runnable local = cursorWatch.captureDraftDelete();
        cancelBackspace();
        if (local != null) local.run();
        else if (buffer.length() > 0) backspaceStep(null);
        else if (activeKeyTarget != null) {
            KeyTarget key = activeKeyTarget;
            EditorActions.Press press = editorActions.captureKeyPress(key.connection, key.session, key::current);
            if (press != null && buffer.length() == 0) backspaceStep(press);
        }
    }
    private BackspaceGesture.DeleteResult backspaceStep(EditorActions.Press press){
        if(pendingCommitInFlight||candidateChoiceInFlight||inputEntryInFlight)return new BackspaceGesture.DeleteResult(false,false);
        if(cursorWatch.holding())return new BackspaceGesture.DeleteResult(false,false);
        BackspaceGesture gesture = backspaceGesture;
        long token = gesture == null ? -1 : gesture.currentToken();
        BackspaceGesture.DeleteResult last = gesture == null ? null : gesture.lastRepeat();
        BooleanSupplier repeatTarget = last == null ? null : gesture.targetAtDown();
        if (last != null && (repeatTarget == null || hasVoiceWork() || (press == null && buffer.length() > 0))) {
            return new BackspaceGesture.DeleteResult(false, false);
        }
        boolean hadUndo=beforeCaret!=null&&beforeCaret.hasUndo(),selected=editorActions.selecting;
        if(beforeCaret!=null)beforeCaret.invalidate();
        if (hasVoiceWork()) {
            // Stopping a capture may synchronously enter a different editor.
            // Never spend the old press on its text or pending composition.
            int session = inputSession;
            long notice = preeditSelection.noticeRevision();
            long generation = shownGeneration;
            String pending = buffer.toString();
            BooleanSupplier target;
            try {
                target = editorActions.captureTarget();
            } catch (RuntimeException unavailable) {
                return new BackspaceGesture.DeleteResult(false, false);
            }
            if (session != inputSession || gesture != backspaceGesture
                    || (gesture != null && token != gesture.currentToken())) {
                return new BackspaceGesture.DeleteResult(false, false);
            }
            cancelVoice();
            if (!target.getAsBoolean() || session != inputSession || hasVoiceWork()
                    || gesture != backspaceGesture || (gesture != null && token != gesture.currentToken())
                    || notice != preeditSelection.noticeRevision() || generation != shownGeneration
                    || !pending.contentEquals(buffer)) return new BackspaceGesture.DeleteResult(false,false);
        }
        if (buffer.length() > 0) {
            buffer.deleteCharAt(buffer.length() - 1);
            page = 0;
            String remaining = buffer.toString();
            EntryField initial = preeditField;
            SplitSelection.Snapshot before = preeditSnapshot;
            int session = inputSession;
            long position = emojiSelectionRevision;
            boolean exhausted = remaining.isEmpty();
            EditorActions.Press next = press;
            if (exhausted) {
                next = press != null && initial != null && !initial.unsafeBoundary && before != null && !password
                        ? press.withDocument(preeditOwner, before.text, before.start, before.end) : null;
                preeditOwner = null;
                preeditField = null;
                preeditSnapshot = null;
            }
            refresh();
            // Keep the original press even when the next tick would cross
            // from pending input to host text. Same spelling can be a new entry.
            EditorActions.Press continuation = next;
            return BackspaceGesture.DeleteResult.pending(() -> {
                if (continuation == null || session != inputSession || position != emojiSelectionRevision
                        || !remaining.contentEquals(buffer) || (exhausted ? preeditField != null : preeditField != initial)) {
                    return new BackspaceGesture.DeleteResult(false, false);
                }
                return backspaceStep(continuation);
            });
        }
        if (!cursorWatch.readyAfterPrefix()) return new BackspaceGesture.DeleteResult(false, false);
        boolean privateAtStart = password;
        BooleanSupplier active = () -> gesture == backspaceGesture
                && (gesture == null || token == gesture.currentToken())
                && buffer.length() == 0 && password == privateAtStart && !hasVoiceWork()
                && !pendingCommitInFlight && !candidateChoiceInFlight && !inputEntryInFlight;
        // A held timer must not resume after a transient move or composition.
        // Pending IME input carries its press through a separate continuation.
        if (last != null && last.caretAfter >= 0 && (!last.completion.getAsBoolean()
                || !editorActions.unchangedForDeletion(last.noticeBeforeEdit, last.caretAfter, last.caretAfter))) {
            return new BackspaceGesture.DeleteResult(false, false);
        }
        EditorActions.Deletion result = editorActions.deleteDetails(false,
                last == null ? null : last.matchesAfter, last == null ? -1 : last.caretAfter, press, active,
                last == null || last.caretAfter < 0 ? null : last.completion, repeatTarget);
        if(!result.accepted)toast(result.failure.message+"。请核对原文");
        if(selected&&editing)rebuild();else if(hadUndo)refresh();
        if (result.changed && gesture != null && gesture == backspaceGesture
                && token == gesture.currentToken() && gesture.phase() == BackspaceGesture.Phase.REPEATING) {
            try {
                if (result.textAfter != null && privateInput()) {
                    return new BackspaceGesture.DeleteResult(false, false);
                }
            } catch (RuntimeException unavailable) {
                return new BackspaceGesture.DeleteResult(false, false);
            }
            // A no-learning result exposes a check only. No plaintext is
            // available to the prefix preview, undo or any subsequent gesture.
            return new BackspaceGesture.DeleteResult(true, result.newline, result.textAfter, result.caretAfter,
                    result.noticeBeforeEdit, result.completion, result.matchesAfter);
        }
        return new BackspaceGesture.DeleteResult(result.changed, result.newline);
    }
    private void enter(){enter(false);}
    private void enter(boolean forceNewline){
        if(inputEntryInFlight||pendingCommitInFlight||candidateChoiceInFlight)return;
        inputEntryInFlight=true;
        try{
            TextWrite selected=new TextWrite(this);inputEntry=selected;
            if(selected.owner==null||!prepareTextWrite(selected,false))return;
            if(!selected.raw.isEmpty()){chooseEntry(selected);return;}
            boolean hadUndo=beforeCaret!=null&&beforeCaret.hasUndo();
            if(!prepareTextWrite(selected,true))return;
            EditorInfo info=getCurrentInputEditorInfo();
            if(!textWriteCurrent(selected,"")||info==null)return;
            int action=info.imeOptions&EditorInfo.IME_MASK_ACTION;
            // The action and newline use the original capability, never a
            // connection reacquired after cleanup or editor-info callbacks.
            boolean offered=action==EditorInfo.IME_ACTION_GO||action==EditorInfo.IME_ACTION_SEARCH||action==EditorInfo.IME_ACTION_SEND
                    ||action==EditorInfo.IME_ACTION_NEXT||action==EditorInfo.IME_ACTION_DONE||action==EditorInfo.IME_ACTION_PREVIOUS;
            boolean noEnterAction=(info.imeOptions&EditorInfo.IME_FLAG_NO_ENTER_ACTION)!=0;
            boolean navigation=action==EditorInfo.IME_ACTION_NEXT||action==EditorInfo.IME_ACTION_PREVIOUS;
            boolean multiline=!password&&(info.inputType&InputType.TYPE_MASK_CLASS)==InputType.TYPE_CLASS_TEXT
                    &&(info.inputType&InputType.TYPE_TEXT_FLAG_MULTI_LINE)!=0;
            boolean enabled=EnterPolicy.read(()->getSharedPreferences("keyboard",0).getBoolean("enterActionsEnabled",false));
            // A text field can expose newline capability on the first
            // Enter. This does not exempt it from a position check. Require
            // every other field property and recheck the full current type.
            EntryField liveMultiline = multiline && voiceField != null
                    && voiceField.matches(info, InputType.TYPE_TEXT_FLAG_MULTI_LINE) ? new EntryField(info) : null;
            if (!cursorWatch.confirmPosition(selected.owner, liveMultiline, -1)) return;
            if(!textWriteCurrent(selected,""))return;
            if(activeKeyTarget!=null&&(!activeKeyTarget.matches(selected.owner)
                    ||!textWriteFields(selected,"")))return;
            EnterPolicy.Decision decision=forceNewline?(multiline?EnterPolicy.Decision.NEWLINE:EnterPolicy.Decision.BLOCK)
                    :EnterPolicy.decide(enabled,offered,navigation,noEnterAction,multiline);
            if(decision==EnterPolicy.Decision.BLOCK){toast("当前单行输入框的回车动作已关闭，请使用应用内按钮");return;}
            boolean editorAction=decision==EnterPolicy.Decision.ACTION;
            if (preeditSelection.earlierReport()) return;
            if (hostReportsComposing() || selected.position != preeditSelection.writeRevision()
                    || selected.composition != preeditSelection.compositionRevision()) return;
            boolean accepted=editorAction?selected.owner.performEditorAction(action):insertEditorText(selected.owner,"\n");
            if(!textWriteCurrent(selected,"")){textWriteWarning(PendingTextCommit.Result.STALE);return;}
            if(!accepted){textWriteWarning(PendingTextCommit.Result.REJECTED);return;}
            // A successful editor action need not insert any text. Only a
            // confirmed newline permits the insertion-specific display hint.
            if(hadUndo)refreshAfterCandidate(!editorAction);
        }catch(RuntimeException uncertain){textWriteWarning(PendingTextCommit.Result.UNCERTAIN);}
        finally{inputEntry=null;inputEntryInFlight=false;}
    }
    private boolean reconcilePreeditSelection(){
        SplitSelection.Snapshot expected=preeditSnapshot;
        TextWrite selected=new TextWrite(this);
        if(!textWriteCurrent(selected,selected.raw)||expected!=preeditSnapshot)return false;
        EntryField field=preeditField;
        if(field!=null&&!field.matches(getCurrentInputEditorInfo())){
            if(field!=preeditField||expected!=preeditSnapshot)return false;
            discardPreedit();
            return true;
        }
        long selection=emojiSelectionRevision;
        SplitSelection.Snapshot actual=expected==null?null:snapshotFrom(selected.owner);
        if(!textWriteCurrent(selected,selected.raw)||expected!=preeditSnapshot
                ||selection!=emojiSelectionRevision)return false;
        if(sameVoiceSnapshot(expected,actual))return false;
        discardPreedit();
        return true;
    }
    // A selection callback can be the only visible evidence of a switch.
    // Do not let an old result revive when the same metadata returns later.
    private void observeVoiceSelection(boolean observed, EditorInfo atEntry) {
        EntryField target = voiceField;
        if (target == null || (voiceCommitOwner == null && !voiceCommitInFlight && voiceUndo == null
                && checkingVoiceUndo == null && toolbarOpening == null
                && toolbarVoice == null && !hasVoiceWork())) return;
        BooleanSupplier editing = editorActions.observedTarget();
        int session = inputSession;
        long epoch = voiceEditEpoch, revision = voiceReviewRevision;
        VoiceCommitUndo undo = checkingVoiceUndo != null ? checkingVoiceUndo : voiceUndo;
        // Keep the first observation even if a reentrant lookup restores the old identity.
        boolean sameField = !observed || (target.matches(atEntry)
                && java.util.Objects.equals(voiceConnectionId, VoiceEditChannel.connection(atEntry)));
        // Once a mismatch is known, retire the operation before another
        // lookup can reenter and dispatch a result or an old Undo.
        if (sameField) {
            InputConnection current = getCurrentInputConnection();
            if (session != inputSession || target != voiceField || epoch != voiceEditEpoch
                    || revision != voiceReviewRevision) return;
            if (current != null && (toolbarOpening == null || toolbarOpening.matches(current))
                    && (heldVoice == null || heldVoice.connection == current)
                    && (toolbarVoice == null || toolbarVoice.connection == current)
                    && (voiceReview == null || reviewConnection == current)
                    && (voiceCommitOwner == null || voiceCommitOwner == current)
                    && (undo == null || undo.belongsTo(current, session))) {
                EditorInfo info = getCurrentInputEditorInfo();
                if (session != inputSession || target != voiceField || epoch != voiceEditEpoch
                        || revision != voiceReviewRevision) return;
                sameField = target.matches(info)
                        && java.util.Objects.equals(voiceConnectionId, VoiceEditChannel.connection(info));
                if (sameField) return;
            }
        }
        if (toolbarOpening != null) toolbarOpening.cancelled = true;
        // A different connection invalidates old actions. A subsequent
        // recording can still bind to its own connection in the same field.
        if (!sameField) {
            voiceField = null;
            voiceConnectionId = null;
        }
        pendingVoiceCaret = -1;
        checkingVoiceUndo = null;
        // Cancellation can synchronously reenter editing on this connection.
        editorActions.verifyTarget(editing, true);
        cancelVoice();
    }

    @Override public void onUpdateSelection(int oldStart,int oldEnd,int newStart,int newEnd,int candidatesStart,int candidatesEnd){
        // Even a duplicate selection notice can contradict an earlier snapshot.
        // Retire the action before the framework or a UI refresh can reenter.
        boolean wasComposing = hostReportsComposing();
        boolean conflictingSpan = candidatesStart != candidatesEnd
                && (candidatesStart >= 0 || candidatesEnd >= 0);
        editorActions.observeDeletion(oldStart, oldEnd, newStart, newEnd, conflictingSpan);
        // A partial or reversed composing range is still a conflict. Remember
        // it for the next voice action even if no recognition is running yet.
        if (conflictingSpan || (candidatesStart == -1 && candidatesEnd == -1)) {
            preeditSelection.voiceComposition(inputSession, conflictingSpan);
        }
        boolean retiredBulk = beforeCaret != null
                && beforeCaret.observeSelection(newStart, newEnd, conflictingSpan);
        if (pendingVoiceCaret >= 0 && (newStart != pendingVoiceCaret || newEnd != pendingVoiceCaret
                || conflictingSpan || (preeditSelection.voiceOrigin() >= 0
                && !VoiceCommitUndo.compatibleOrigin(preeditSelection.voiceOrigin(), pendingVoiceCaret,
                        oldStart, oldEnd)))) {
            pendingVoiceCaret = -1;
        }
        boolean retiredUndo = voiceUndo != null
                && (!voiceUndo.acceptsNotice(oldStart, oldEnd, newStart, newEnd) || conflictingSpan);
        if (retiredUndo) voiceUndo = null;
        if (checkingVoiceUndo != null && (!checkingVoiceUndo.acceptsNotice(oldStart, oldEnd, newStart, newEnd) || conflictingSpan)) {
            checkingVoiceUndo = null;
        }
        final int session=inputSession;
        boolean moved=oldStart!=newStart||oldEnd!=newEnd;
        final long notice = preeditSelection.beginNotice(newStart, newEnd, moved || conflictingSpan);
        composingSession = inputSession;
        hostComposing = candidatesStart >= 0 && candidatesEnd > candidatesStart;
        boolean composing = hostReportsComposing();
        cursorWatch.observePrefixSelection(newStart, newEnd, moved, conflictingSpan || composing);
        boolean compositionChanged = composing != wasComposing;
        // Invalidate stale actions before a framework callback can reenter.
        boolean unreadable=buffer.length()>0 && preeditSnapshot==null;
        boolean corroborated = !moved && !wasComposing && !composing && !conflictingSpan
                && preeditSelection.repeatedPosition(newStart,newEnd);
        boolean unverifiedNotice=unreadable && !moved && !corroborated
                && preeditSelection.expectedInsertion(newStart,newEnd)==null;
        boolean retire=unverifiedNotice && !preeditSelection.publishing();
        // A stationary report can name a *different* range. Retire that
        // preedit before entering framework callbacks. A cached readback
        // or a subsequent return to the same offsets must not revive it.
        SplitSelection.Snapshot original = preeditSnapshot;
        boolean displaced = original != null && buffer.length() > 0
                && !preeditSelection.publishing()
                && (newStart != original.start || newEnd != original.end);
        boolean possibleEcho = displaced && preeditField != null
                && preeditSelection.earlierInsertion(oldStart, oldEnd, newStart, newEnd,
                        original.start, original.end);
        boolean external=preeditSelection.externalMove(oldStart,oldEnd,newStart,newEnd,unreadable);
        if (!conflictingSpan && !composing) cursorWatch.reportedOpening(session, moved, corroborated, notice);
        boolean cleared=(displaced && !possibleEcho) || (unreadable && (external || compositionChanged));
        // Check the origin before clearing a moved preedit. Otherwise an
        // old queued confirmation could outlive the field as a plain space.
        if ((preeditField != null || cursorWatch.repeats != null) && (cursorWatch.preeditNotice(preeditField)
                || session != inputSession || !preeditSelection.isLatestNotice(notice))) return;
        if(cleared)discardPreedit();
        else if(retire)shownGeneration++;
        if (possibleEcho) {
            // A user can move to exactly the offset of a delayed echo.
            // Recheck before a nested callback can put the caret back and
            // accept the old action. Block only this field during the read.
            EntryField pending = preeditField;
            java.util.function.BooleanSupplier permission = pending.preeditCurrent;
            pending.preeditCurrent = () -> false;
            try {
                cleared = reconcilePreeditSelection();
            } finally {
                pending.preeditCurrent = permission;
            }
            if (session != inputSession || !preeditSelection.isLatestNotice(notice)) return;
            if (preeditField != pending && buffer.length() == 0) cleared = true;
        }
        if (cursorWatch.holding()) {
            if (conflictingSpan || composing) cursorWatch.discardDraft();
            else cursorWatch.observeField(getCurrentInputEditorInfo());
            if (session != inputSession || !preeditSelection.isLatestNotice(notice)) return;
        }
        if (retiredBulk && backspaceGesture != null
                && backspaceGesture.phase() == BackspaceGesture.Phase.BULK_PREVIEW) {
            cancelBackspace();
            if (session != inputSession || !preeditSelection.isLatestNotice(notice)) return;
        }
        observeVoiceSelection(false, null);
        if(session!=inputSession || !preeditSelection.isLatestNotice(notice))return;
        Object field=preeditField;
        super.onUpdateSelection(oldStart,oldEnd,newStart,newEnd,candidatesStart,candidatesEnd);
        if(session!=inputSession || !preeditSelection.isLatestNotice(notice))return;
        if(external && !cleared && field==preeditField && buffer.length()>0)
            cleared=reconcilePreeditSelection();
        if(session!=inputSession || !preeditSelection.isLatestNotice(notice))return;
        if (moved) emojiSelectionRevision++;
        // A host can start or finish composing without moving the caret.
        // request() clears the previous generation before checking eligibility.
        if (mathAssociation != null) {
            mathAssociation.selectionChanged(newStart, newEnd, composing, moved || compositionChanged);
        }
        if(phraseAssociation!=null)phraseAssociation.selectionChanged(newStart,newEnd,composing,moved);
        editorActions.selection(newStart,newEnd);
        if(heldVoice!=null&&heldVoice.before!=null&&(newStart!=heldVoice.before.start||newEnd!=heldVoice.before.end))heldVoice.contextChanged=true;
        if (cleared || retire || retiredUndo || retiredBulk) refresh();
        if(moved&&((personalPanel!=null&&personalPanel.splitSelectionChanged())||emojiPanelActive()))rebuild();
    }
    private final EnterSequenceTracker hardwareEnterSequences=new EnterSequenceTracker();
    private static boolean isHardwareEnter(int code){return code==KeyEvent.KEYCODE_ENTER||code==KeyEvent.KEYCODE_NUMPAD_ENTER;}
    @Override public boolean onKeyDown(int keyCode,KeyEvent event){
        int device = event.getDeviceId();
        long time = event.getDownTime();
        if (cursorWatch.retiredKeys.owns(device,keyCode,time)) return true;
        if (cursorWatch.releasedKeys.owns(device,keyCode,time)) {
            // A late repeat is never a fresh press. Some keyboards reuse
            // their timestamp on a new non-repeated DOWN after release.
            if (event.getRepeatCount() > 0) return true;
            cursorWatch.releasedKeys.abandon(device,keyCode);
        }
        int unicode = event.getUnicodeChar();
        boolean shortcut = event.isCtrlPressed() || event.isAltPressed();
        boolean textKey = keyCode == KeyEvent.KEYCODE_SPACE || keyCode == KeyEvent.KEYCODE_DEL
                || (!isHardwareEnter(keyCode) && unicode >= 32 && unicode < 128);
        boolean activeKey = cursorWatch.repeats != null && cursorWatch.repeats.keys.owns(device,keyCode,time);
        if (event.getRepeatCount() > 0 && (textKey || event.isPrintingKey())) {
            // Do not hand half a press to a different action when a
            // modifier changes. A shortcut must have started as one.
            if (!activeKey && cursorWatch.passedShortcuts.pending(device,time)) {
                if (cursorWatch.repeats == null && cursorWatch.textKeys.pending(device,time)) return true;
                return super.onKeyDown(keyCode,event);
            }
            if (shortcut) return true;
        }
        boolean repeating = textKey && event.getRepeatCount() > 0 && !shortcut;
        if (repeating && (cursorWatch.repeats == null || cursorWatch.repeats.session != inputSession
                || !cursorWatch.repeats.keys.owns(device,keyCode,time))) return true;
        Runnable localDelete = null;
        if (keyCode == KeyEvent.KEYCODE_DEL) {
            // Bind before any lookup that can focus a different editor.
            if (cursorWatch.draftDeletes.owns(device,keyCode,time)) return true;
            if (!event.isCtrlPressed() && !event.isAltPressed()) localDelete = cursorWatch.captureDraftDelete();
            if (localDelete != null) {
                cursorWatch.draftDeletes.own(device,keyCode,time);
                if (event.getRepeatCount() > 0) return true;
            }
        }
        // Reserve the matching UP before a getter can start another input.
        // Only the original live target below can authorize auto-repeat.
        boolean firstText = textKey && !shortcut && localDelete == null && event.getRepeatCount() == 0;
        if (firstText) cursorWatch.textKeys.reserve(device,time);
        int session = inputSession;
        long position = preeditSelection.writeRevision();
        long composition = preeditSelection.compositionRevision();
        EntryField pending = preeditField;
        InputConnection owner = getCurrentInputConnection();
        EditorInfo live = getCurrentInputEditorInfo();
        EntryField field = new EntryField(live);
        if (session != inputSession || pending != preeditField) return true;
        boolean crossed = pending != null && cursorWatch.retireChangedPreedit(pending, live, owner);
        if (repeating && (crossed || cursorWatch.repeats == null || !cursorWatch.repeats.matches(owner, live))) {
            cursorWatch.repeats = null;
            return true;
        }
        if (crossed) {
            // A fresh letter may start a new composition after all the
            // original key's checks below. Do not reinterpret an old
            // confirmation, command or deletion as an edit in the new field.
            if (++session != inputSession || preeditField != null) return true;
            boolean letter = unicode >= 'a' && unicode <= 'z' || unicode >= 'A' && unicode <= 'Z';
            boolean edit = textKey || isHardwareEnter(keyCode)
                    || keyCode == KeyEvent.KEYCODE_ESCAPE || keyCode == KeyEvent.KEYCODE_PAGE_UP
                    || keyCode == KeyEvent.KEYCODE_PAGE_DOWN;
            if (edit && !password && !shortcut
                    && (!letter || event.getRepeatCount() != 0)) {
                if (keyCode == KeyEvent.KEYCODE_DEL) {
                    if (firstText) cursorWatch.releaseTextKey(device,keyCode,time);
                    cursorWatch.draftDeletes.own(device,keyCode,time);
                } else if (!textKey) cursorWatch.retiredKeys.own(device,keyCode,time);
                return true;
            }
        }
        cancelBackspace();
        cancelHoldForOtherInput();
        if (session != inputSession) return true;
        // A held or duplicated Enter must not confirm a candidate and then execute another action.
        if(isHardwareEnter(keyCode)&&hardwareEnterSequences.owns(event.getDeviceId(),keyCode,event.getDownTime()))return true;
        if(isHardwareEnter(keyCode)&&event.getRepeatCount()>0&&!event.isCtrlPressed()&&!event.isAltPressed())return true;
        if(shortcut){
            if(isHardwareEnter(keyCode)&&event.getRepeatCount()==0)hardwareEnterSequences.abandon(event.getDeviceId(),keyCode);
            // Keep the original shortcut owner through release, even when
            // Ctrl or Alt is lifted before its text key.
            if(event.getRepeatCount()==0 && (textKey || event.isPrintingKey()))
                cursorWatch.passedShortcuts.reserve(device,time);
            return super.onKeyDown(keyCode,event);
        }
        if (owner == null) {
            if (firstText) cursorWatch.releaseTextKey(device,keyCode,time);
            return localDelete != null || super.onKeyDown(keyCode,event);
        }
        // The same physical key may cross our own protective reset once,
        // but never a nested editor switch or a second metadata change.
        if (adoptPasswordSurface()) {
            if (!password) return true;
            session++;
        }
        if (session != inputSession || owner != getCurrentInputConnection()
                || !field.matches(getCurrentInputEditorInfo()) || session != inputSession) return true;
        if (position != preeditSelection.writeRevision()
                || composition != preeditSelection.compositionRevision()) return true;
        if (localDelete != null) {
            localDelete.run();
            return true;
        }
        EmojiPanel.Search search=emojiSearchView;
        if (search != null && (!emojiPanelActive() || !isInputViewShown())) search = null;
        if (repeating && (cursorWatch.repeats == null || !cursorWatch.repeats.targets(search))) {
            cursorWatch.repeats = null;
            return true;
        }
        if (firstText) cursorWatch.holdTextKey(device,keyCode,time,owner,live,field,search);
        if(search!=null){
            if(keyCode==KeyEvent.KEYCODE_ESCAPE){search.close();return true;}
            if(keyCode==KeyEvent.KEYCODE_DEL){search.backspace();return true;}
            if(isHardwareEnter(keyCode)){
                hardwareEnterSequences.own(event.getDeviceId(),keyCode,event.getDownTime());
                search.chooseFirst();
                return true;
            }
            if(unicode>=32&&unicode<127){search.append(unicode);return true;}
        }
        if(keyCode==KeyEvent.KEYCODE_ESCAPE&&buffer.length()>0){if(commitPending(""))refresh();return true;}
        if((keyCode==KeyEvent.KEYCODE_PAGE_UP||keyCode==KeyEvent.KEYCODE_PAGE_DOWN)&&buffer.length()>0){moveCandidatePage(keyCode==KeyEvent.KEYCODE_PAGE_UP?-1:1);return true;}
        if (keyCode == KeyEvent.KEYCODE_DEL) {
            if (buffer.length() > 0) {
                backspace();
            } else {
                EditorActions.Press press = editorActions.captureKeyPress(owner, session,
                        () -> field.matches(getCurrentInputEditorInfo()));
                if (press != null && buffer.length() == 0 && position == preeditSelection.writeRevision()
                        && composition == preeditSelection.compositionRevision()) backspaceStep(press);
            }
            return true;
        }
        if(keyCode==KeyEvent.KEYCODE_SPACE){if(event.isShiftPressed()){if(!finishRaw())return true;english=!english;rebuild();}else space();return true;}
        if(isHardwareEnter(keyCode)){hardwareEnterSequences.own(event.getDeviceId(),keyCode,event.getDownTime());enter(event.isShiftPressed());return true;}
        if(!english&&!password&&MixedComposition.active(buffer)&&unicode>=32&&unicode<127){key(String.valueOf((char)unicode));return true;}
        if(unicode>='0'&&unicode<='9'&&buffer.toString().startsWith("\\")&&DataFiles.ready&&NativeBridge.lookup(buffer.toString()+(char)unicode,0).length>0){key(String.valueOf((char)unicode));return true;}
        if(unicode>='1'&&unicode<='9'&&buffer.length()>0){choose(unicode-'1');return true;}
        if(unicode>0&&unicode<128){if(",.?!;:".indexOf(unicode)>=0)punctuation((char)unicode);else key(String.valueOf((char)unicode));return true;}return super.onKeyDown(keyCode,event);
    }
    private boolean hasVoiceWork(){return recognizer!=null||offlineTask!=null||voiceReview!=null||heldVoice!=null||(voiceHold!=null&&voiceHold.busy());}
    private long voiceEditEpoch;
    private void cancelHoldForOtherInput(){
        voiceEditEpoch++;
        clearVoiceUndo();
        if(voiceHold!=null&&voiceHold.busy())voiceHold.cancel(VoiceHoldController.CancelReason.OTHER_INPUT);
    }
    private void clearVoiceUndo(){
        if(voiceUndo==null)return;
        voiceUndo=null;
        refreshCompositionStatus();
    }
    private final VoiceUndoTouch voiceUndoTouch = new VoiceUndoTouch();

    // Delegate accepted gestures, keyboard activation and accessibility actions
    // to TextView. A changed target must finish the old gesture as a cancellation.
    static TextView createUndoLabel(Context context, UndoLabelBinding binding) {
        return new TextView(context) {
            @Override public boolean dispatchTouchEvent(MotionEvent event) {
                if (!binding.cancelTouch(this, event)) return super.dispatchTouchEvent(event);
                MotionEvent cancelled = MotionEvent.obtain(event);
                try {
                    cancelled.setAction(MotionEvent.ACTION_CANCEL);
                    super.dispatchTouchEvent(cancelled);
                    return true;
                } finally {
                    cancelled.recycle();
                }
            }
        };
    }

    // Shared by voice and bulk undo. A View can deliver a posted click to a
    // replacement listener, or still be pressed when a confirmation key is released.
    static class UndoLabelBinding {
        private java.lang.ref.WeakReference<View> boundView;
        private java.lang.ref.WeakReference<Object> action;
        private java.lang.ref.WeakReference<Object> downAction;

        void bind(View view, Object next) {
            if (!boundTo(view)) {
                boundView = new java.lang.ref.WeakReference<>(view);
                downAction = null;
                cancelPress();
            } else if (action != null && action.get() == next) {
                return;
            }
            view.cancelPendingInputEvents();
            view.setPressed(false);
            action = new java.lang.ref.WeakReference<>(next);
        }

        private boolean boundTo(View view) {
            return boundView != null && boundView.get() == view;
        }

        boolean active(View view) { return true; }
        void beginPress() {}
        void cancelPress() {}
        boolean endPress() { return true; }

        boolean accepts(View view, Object expected) {
            return boundTo(view) && active(view) && downAction == null
                    && action != null && action.get() == expected;
        }

        boolean cancelTouch(View view, MotionEvent event) {
            if (!boundTo(view) || !active(view)) return false;
            int type = event.getActionMasked();
            if (type == MotionEvent.ACTION_DOWN) {
                downAction = action;
                beginPress();
            } else if (type == MotionEvent.ACTION_CANCEL) {
                downAction = null;
                cancelPress();
            } else if (type == MotionEvent.ACTION_UP) {
                boolean current = endPress();
                boolean stale = !current || downAction != action;
                downAction = null;
                return stale;
            }
            return false;
        }
    }

    // A cursor anchor has no request ID. It can veto an action, never grant one.
    private final class VoiceUndoTouch extends UndoLabelBinding {
        private java.lang.ref.WeakReference<VoiceCommitUndo> pressed;
        private java.lang.ref.WeakReference<VoiceCommitUndo> requested;

        @Override boolean active(View view) { return view == composition; }

        // Give the main queue one short opportunity to deliver a conflicting
        // editor notice. An anchor has no request ID and cannot authorize an edit.
        private static final long NOTICE_DELAY_MS = 32;
        private static final long MAX_CLICK_AGE_MS = 200;
        private java.lang.ref.WeakReference<VoiceCommitUndo> released;
        private java.lang.ref.WeakReference<VoiceCommitUndo> queued;

        private void retire(java.lang.ref.WeakReference<VoiceCommitUndo> click) {
            if (queued != click) return;
            queued = null;
            if (voiceUndo != null && voiceUndo == click.get()) clearVoiceUndo();
        }

        void activate(View view, VoiceCommitUndo undo, int session, InputConnection owner) {
            if (voiceUndo != undo || session != inputSession || password || !accepts(view, undo)) return;
            if (undo.receipt != null) {
                undoVoiceInsertion(undo, session, owner);
                return;
            }
            if (queued != null && queued.get() == undo) return;
            long start = SystemClock.elapsedRealtime();
            long revision = voiceReviewRevision;
            long epoch = voiceEditEpoch;
            boolean fromTouch = released != null && released.get() == undo;
            released = null;
            java.lang.ref.WeakReference<VoiceCommitUndo> click = new java.lang.ref.WeakReference<>(undo);
            queued = click;
            if (!fromTouch) {
                // Confirmation keys and accessibility clicks have no touch DOWN.
                pressed = click;
                try {
                    request(undo, click);
                } finally {
                    if (pressed == click) pressed = null;
                }
            }
            BooleanSupplier current = () -> {
                long elapsed = SystemClock.elapsedRealtime() - start;
                return queued == click && elapsed >= 0 && elapsed <= MAX_CLICK_AGE_MS
                        && session == inputSession && epoch == voiceEditEpoch
                        && revision == voiceReviewRevision && !password && active(view);
            };
            if (!current.getAsBoolean() || undo != voiceUndo || !voiceScope(session, owner, true)
                    || !current.getAsBoolean() || undo != voiceUndo || !accepts(view, undo)) {
                retire(click);
                return;
            }
            if (!keyHandler.postDelayed(() -> {
                if (queued != click) return;
                if (!current.getAsBoolean() || undo != voiceUndo || !accepts(view, undo)) {
                    retire(click);
                    return;
                }
                try {
                    undo.dispatch(current, () -> undoVoiceInsertion(undo, session, owner));
                } finally {
                    if (queued == click) queued = null;
                }
            }, NOTICE_DELAY_MS)) {
                retire(click);
            }
        }

        @Override void beginPress() {
            queued = null;
            released = null;
            VoiceCommitUndo undo = voiceUndo;
            pressed = undo == null ? null : new java.lang.ref.WeakReference<>(undo);
            requested = null;
            if (undo != null && undo.receipt == null && !password) request(undo, pressed);
        }

        @Override void cancelPress() {
            queued = null;
            released = null;
            pressed = null;
            requested = null;
        }

        @Override boolean endPress() {
            boolean current = pressed == null ? voiceUndo == null
                    : voiceUndo != null && pressed.get() == voiceUndo;
            released = current ? pressed : null;
            pressed = null;
            return current;
        }

        private void request(VoiceCommitUndo undo, java.lang.ref.WeakReference<VoiceCommitUndo> press) {
            int session = inputSession;
            InputConnection editor = getCurrentInputConnection();
            if (undo != voiceUndo || session != inputSession) return;
            // Even a transient mismatch during down invalidates this undo.
            // Retire it before any further lookup could run an old click.
            if (!undo.belongsTo(editor, session)) {
                clearVoiceUndo();
                return;
            }
            if (pressed != press || password || voiceField == null) return;
            observeVoiceSelection(false, null);
            if (undo != voiceUndo || session != inputSession || pressed != press
                    || password || voiceField == null) return;
            requested = press;
            boolean scheduled = false;
            try {
                scheduled = Build.VERSION.SDK_INT >= 33
                        ? editor.requestCursorUpdates(cursorWatch.mode(editor),
                                InputConnection.CURSOR_UPDATE_FILTER_INSERTION_MARKER)
                        : editor.requestCursorUpdates(InputConnection.CURSOR_UPDATE_IMMEDIATE);
            } catch (RuntimeException unsupported) {
                // The independent hint is optional. Preserve all existing checks.
            } finally {
                if (!scheduled && requested == press) requested = null;
            }
        }

        private boolean targets(VoiceCommitUndo undo) {
            return undo != null && ((pressed != null && pressed.get() == undo)
                    || (released != null && released.get() == undo)
                    || (queued != null && queued.get() == undo)
                    || (requested != null && requested.get() == undo));
        }

        boolean observe(CursorAnchorInfo info) {
            if (info == null) return false;
            // A conflict can arrive inside the first lookup or after a refused request.
            VoiceCommitUndo undo = targets(checkingVoiceUndo) ? checkingVoiceUndo : voiceUndo;
            // The editor may have sent the only conflicting anchor while
            // Undo was visible, before DOWN or between cancelled gestures.
            // Absence of a press must not preserve an obsolete ordinary undo.
            // Keep the receiving field's own receipt protocol unchanged.
            if (undo == null) return false;
            // While a previous press is still down its cursor request can
            // outlive that insertion. Do not charge that untagged callback
            // to a different undo. UP still rejects the old click.
            if (!targets(undo) && (pressed != null || undo.receipt != null)) return false;
            int start = info.getSelectionStart(), end = info.getSelectionEnd();
            if (info.getComposingTextStart() < 0 && (undo.atCaret(start, end)
                    || (start == -1 && end == -1))) return false;
            if (requested != null && requested.get() == undo) requested = null;
            if (checkingVoiceUndo == undo) checkingVoiceUndo = null;
            if (voiceUndo != undo) return false;
            voiceUndo = null;
            return true;
        }
    }

    private boolean observeTypingAnchor(int start, int end, int composing) {
        long serial = ++cursorWatch.anchorSerial;
        SplitSelection.Snapshot original = preeditSnapshot;
        EntryField field = preeditField;
        if ((field != null || cursorWatch.repeats != null) && (cursorWatch.preeditNotice(field)
                || serial != cursorWatch.anchorSerial)) return false;
        if (composing < 0 && original != null && field != null && buffer.length() > 0
                && !preeditSelection.publishing() && (start != original.start || end != original.end)
                && preeditSelection.earlierInsertion(start, end, start, end, original.start, original.end)) {
            int session = inputSession;
            boolean prior = cursorWatch.confirmsEarlierCaret(field, original);
            if (session != inputSession || field != preeditField || original != preeditSnapshot) return false;
            if (prior) return false;
            // Failed readback must not restore a stale choice. A nested report
            // already owns its offset history, so never replay the outer one.
            if (serial == cursorWatch.anchorSerial) preeditSelection.writeAnchor(start, end);
            discardPreedit();
            return true;
        }
        boolean conflict = preeditSelection.writeAnchor(start, end);
        if (buffer.length() > 0 && !preeditSelection.publishing()
                && (composing >= 0 || (original == null ? conflict
                    : start != original.start || end != original.end))) {
            // Retire the old generation before a callback can reenter.
            discardPreedit();
            return true;
        }
        return false;
    }

    @Override public void onUpdateCursorAnchorInfo(CursorAnchorInfo info) {
        BooleanSupplier previous = editorActions.observedTarget();
        int session = inputSession;
        long epoch = voiceEditEpoch;
        boolean retiredBulk = false;
        boolean retiredPreedit = false;
        if (info != null && !password) {
            int start = info.getSelectionStart();
            int end = info.getSelectionEnd();
            int composing = info.getComposingTextStart();
            // An anchor can omit composition information. An absent value
            // does not override an explicit conflict from an earlier callback.
            if (composing >= 0) preeditSelection.voiceComposition(inputSession, true);
            if (composing >= 0 || start != -1 || end != -1) {
                long previousAnchor = cursorWatch.anchorSerial;
                long previousNotice = preeditSelection.noticeRevision();
                retiredPreedit = observeTypingAnchor(start, end, composing);
                if (session != inputSession || epoch != voiceEditEpoch
                        || previousAnchor + 1 != cursorWatch.anchorSerial
                        || !preeditSelection.isLatestNotice(previousNotice)) {
                    if (retiredPreedit && session == inputSession) refresh();
                    return;
                }
                editorActions.observeDeletion(start, end, composing >= 0);
                retiredBulk = beforeCaret != null && beforeCaret.observeSelection(start, end, composing >= 0);
                if (voiceConnectionId == null && (voiceCommitInFlight || voiceCommitOwner != null
                        || heldVoice != null || (voiceHold != null && voiceHold.busy())
                        || checkingVoiceUndo != null)) {
                    preeditSelection.observeVoiceAnchor(start, end, composing);
                    if (pendingVoiceCaret >= 0 && (composing >= 0
                            || start != pendingVoiceCaret || end != pendingVoiceCaret)) {
                        pendingVoiceCaret = -1;
                    }
                    if (checkingVoiceUndo != null && (composing >= 0
                            || !checkingVoiceUndo.atCaret(start, end))) {
                        checkingVoiceUndo = null;
                    }
                }
            }
        }
        boolean retiredVoice = voiceUndoTouch.observe(info);
        // Let voice see the first connection. Check the original binding even
        // if the anchor has no offsets and no voice callback is pending.
        observeVoiceSelection(false, null);
        editorActions.verifyTarget(previous, session != inputSession || epoch != voiceEditEpoch);
        if (retiredBulk && session == inputSession) {
            if (backspaceGesture != null && backspaceGesture.phase() == BackspaceGesture.Phase.BULK_PREVIEW) {
                cancelBackspace();
            }
        }
        if (session == inputSession) {
            if (retiredPreedit) refresh();
            else if (retiredBulk || retiredVoice) refreshCompositionStatus();
        }
        super.onUpdateCursorAnchorInfo(info);
    }

    private boolean showVoiceUndo(){
        VoiceCommitUndo undo=voiceUndo;
        if(undo==null||buffer.length()!=0)return false;
        int session=inputSession;
        // Looking up the current editor can itself cancel or render a newer result.
        Object label=composition;
        InputConnection owner=getCurrentInputConnection();
        if(voiceUndo!=undo||composition!=label)return true;
        boolean current = undo.belongsTo(owner, session) && voiceScope(session, owner, true);
        if (voiceUndo != undo || composition != label) return true;
        if (!current) {
            voiceUndo=null;
            return false;
        }
        composition.setText("已插入语音文字 · 点此撤销本次");
        composition.setContentDescription("撤销本次语音插入");
        composition.setTextColor(getColor(R.color.accent));
        composition.setMinHeight(dp(36));
        voiceUndoTouch.bind(composition, undo);
        composition.setOnClickListener(view -> {
            // A callback into the label during DOWN must not consume the undo
            // before UP, including a gesture which will later be cancelled.
            voiceUndoTouch.activate(view, undo, session, owner);
        });
        return true;
    }
    private static boolean voiceComposingSpan(CharSequence value) {
        if (!(value instanceof android.text.Spanned)) return false;
        android.text.Spanned styled = (android.text.Spanned) value;
        for (Object span : styled.getSpans(0, styled.length(), Object.class)) {
            if ((styled.getSpanFlags(span) & android.text.Spanned.SPAN_COMPOSING) != 0) return true;
        }
        return false;
    }

    // The nearby characters can match a cached snapshot even while composition
    // changes the range affected by commitText or deleteSurroundingText.
    // A plain reply adds no evidence. Keep every existing position check.
    private static CharSequence voiceNeighbor(InputConnection editor, int units, boolean left) {
        int flags = InputConnection.GET_TEXT_WITH_STYLES;
        CharSequence value = left ? editor.getTextBeforeCursor(units, flags)
                : editor.getTextAfterCursor(units, flags);
        if (value == null || value.length() > units || voiceComposingSpan(value)) return null;
        return value;
    }

    // An editor can return a cached ExtractedText after its live caret has moved.
    // Corroborate before showing Undo and again at the destructive operation.
    private boolean verifyVoiceTarget(VoiceCommitUndo undo, InputConnection editor,
                                      BooleanSupplier current, boolean finalRead) {
        try {
            if (!current.getAsBoolean()) return false;
            if (Build.VERSION.SDK_INT >= 31) {
                // The position reply can be fresher than both the extracted
                // document and the separate read before the caret.
                SurroundingText window = editor.getSurroundingText(
                        undo.positionWidth(finalRead), undo.rightRequest(), InputConnection.GET_TEXT_WITH_STYLES);
                return window != null && undo.samePosition(window.getText(), window.getSelectionStart(),
                        window.getSelectionEnd(), window.getOffset(), finalRead)
                        && !voiceComposingSpan(window.getText()) && current.getAsBoolean();
            }
            // An opted-in field still checks the exact insertion on its UI thread.
            if (undo.receipt == null && !undo.unambiguous()) return false;
            CharSequence selected = editor.getSelectedText(0);
            if (selected != null && selected.length() != 0) return false;
            return current.getAsBoolean()
                    && undo.leftMatches(voiceNeighbor(editor, undo.leftRequest(), true))
                    && current.getAsBoolean()
                    && undo.rightMatches(voiceNeighbor(editor, undo.rightRequest(), false))
                    && current.getAsBoolean();
        } catch (RuntimeException unavailable) {
            return false;
        }
    }

    private void undoVoiceInsertion(VoiceCommitUndo undo, int session, InputConnection owner) {
        if (undo == null || undo != voiceUndo || !undo.belongsTo(owner, session)) return;
        long selection = emojiSelectionRevision;
        long epoch = voiceEditEpoch, revision = voiceReviewRevision;
        VoiceCommitUndo.Result result;
        checkingVoiceUndo = undo;
        try {
            clearVoiceUndo();
            BooleanSupplier current = () -> voiceResultCurrent(owner, session, revision, epoch)
                    && voiceUndo == null && buffer.length() == 0 && !hostReportsComposing();
            result = undo.restore(
                    current,
                    () -> writableSnapshot(owner),
                    units -> {
                        // Observe conflicting notifications during validation, including
                        // in the last lookup, even if text responses are cached.
                        // A delayed acknowledgement can report the original move to the
                        // inserted caret. Only our own field checks the exact receipt,
                        // insertion and live caret again on the editing thread.
                        BooleanSupplier unchanged = () -> current.getAsBoolean()
                                && checkingVoiceUndo == undo && undo.dispatchCurrent()
                                && (selection == emojiSelectionRevision || undo.receipt != null);
                        if (!verifyVoiceTarget(undo, owner, unchanged, false)) return false;
                        if (!undo.finalLeftMatches(voiceNeighbor(owner, undo.finalLeftRequest(), true))
                                || !unchanged.getAsBoolean()) return false;
                        if (undo.receipt != null) {
                            // Recheck local ownership on the editor thread. Do not invoke
                            // another editor call inside the receiving view's callback.
                            return VoiceEditChannel.send(owner, undo.receipt, null, undo.insertedDocument(),
                                    () -> checkingVoiceUndo == undo && inputSession == session && !password
                                            && isInputViewShown()
                                            && voiceReviewRevision == revision && voiceEditEpoch == epoch
                                            && buffer.length() == 0 && !hostReportsComposing());
                        }
                        // A later caret can have the same preceding code point.
                        // Check the other edge independently of the earlier snapshot.
                        // The editor may also reenter while answering this last read.
                        if (!undo.finalRightMatches(voiceNeighbor(owner, undo.finalRightRequest(), false))
                                || !unchanged.getAsBoolean()) return false;
                        // Even a unique neighbor can have moved since the first
                        // position read. Check the absolute offset again when possible.
                        if (Build.VERSION.SDK_INT >= 31 && !verifyVoiceTarget(undo, owner, unchanged, true)) {
                            return false;
                        }
                        // A live range can disagree with every cached caret window.
                        // Consider only its presence. Never keep the selected text.
                        CharSequence active = owner.getSelectedText(0);
                        if ((active != null && active.length() != 0) || !unchanged.getAsBoolean()) {
                            return false;
                        }
                        checkingVoiceUndo = null;
                        return owner.deleteSurroundingText(units, 0);
                    });
        } finally {
            if (checkingVoiceUndo == undo) checkingVoiceUndo = null;
        }
        if (result != VoiceCommitUndo.Result.RESTORED && session == inputSession && revision == voiceReviewRevision) {
            toast("未确认撤销结果，请核对原文");
        }
        refresh();
    }
    @Override public boolean onKeyUp(int keyCode,KeyEvent event){
        int device=event.getDeviceId();
        long time=event.getDownTime();
        if (cursorWatch.retiredKeys.release(device,keyCode,time)) return true;
        if (cursorWatch.draftDeletes.release(device,keyCode,time)) {
            cursorWatch.releasedKeys.own(device,keyCode,time);
            return true;
        }
        if (cursorWatch.releasedKeys.owns(device,keyCode,time)) return true;
        if (cursorWatch.repeats != null && cursorWatch.repeats.keys.owns(device,keyCode,time))
            return cursorWatch.releaseTextKey(device,keyCode,time);
        if (keyCode==KeyEvent.KEYCODE_DEL || keyCode==KeyEvent.KEYCODE_SPACE || event.isPrintingKey()) {
            if (cursorWatch.passedShortcuts.release(device,time)) return super.onKeyUp(keyCode,event);
            if (cursorWatch.releaseTextKey(device,keyCode,time)) return true;
        }
        if(isHardwareEnter(keyCode)&&hardwareEnterSequences.release(event.getDeviceId(),keyCode,event.getDownTime()))return true;
        return super.onKeyUp(keyCode,event);
    }
    /** One engine object belongs to one immutable gesture, independently of the legacy click-to-review path. */
    private final class HeldVoice implements OfflineVoice.Listener {
        final long captureSequence=++voiceCaptureSequence;
        private boolean warningHandled;
        // Start before the first snapshot. A temporary change can be gone by release.
        final BooleanSupplier fieldStable = VoiceEditChannel.unchangedField(voiceConnectionId);
        final VoiceHoldController.Token token;final OfflineVoice.Task task;final InputConnection connection;
        final SplitSelection.Snapshot before;final String composing;final VoiceResultPolicy resultPolicy;boolean contextChanged;
        final long selectionNotice, anchorNotice;

        HeldVoice(VoiceHoldController.Token owned, InputConnection editor, long notice, long anchors) {
            anchorNotice = anchors;
            token = owned;
            connection = editor;
            selectionNotice = notice;
            before = voiceSnapshot(editor);
            composing = buffer.toString();
            resultPolicy=captureVoiceResultPolicy();
            task = new OfflineVoice.Task(WangshuIme.this, this);
        }

        private boolean owns() {
            if (heldVoice != this || token.inputSession != inputSession) return false;
            boolean current = voiceScope(token.inputSession, connection, true);
            if (heldVoice != this || token.inputSession != inputSession) return false;
            if (!current) voiceHold.cancel(token, VoiceHoldController.CancelReason.INPUT_CHANGED);
            return current;
        }
        public void state(String text){if(owns())voiceHold.engineState(token,text.contains("点击")?"本地聆听 · 按住说话，松手结束":text);}
        public void partial(String text){if(owns())voiceHold.partial(token,text);}
        public void result(String text){if(owns())voiceHold.result(token,formatVoiceResult(resultPolicy,text));}
        public void failure(String text){if(owns())voiceHold.failure(token,text);}
        public void captureWarning(){
            if (warningHandled) return;
            warningHandled = true;
            if (captureSequence != voiceCaptureSequence || password) return;
            if(owns())voiceHold.cancel(token,VoiceHoldController.CancelReason.RECOGNIZER_FAILURE);
            warnCaptureCleanup(captureSequence, token.inputSession, connection);
        }
    }
    private HeldVoice ownedVoice(VoiceHoldController.Token token){return heldVoice!=null&&heldVoice.token.equals(token)?heldVoice:null;}
    private void loadVoiceHoldSettings(){
        if(voiceHold==null)return;
        SharedPreferences preferences=getSharedPreferences(VoiceHoldSettings.PREFERENCES,0);
        int value=VoiceHoldSettings.read(()->preferences.getInt(VoiceHoldSettings.RIGHT_ACTION,VoiceHoldSettings.NEWLINE));
        VoiceHoldSettings.apply(voiceHold,value);
    }
    private void createVoiceHold(){
        VoiceHoldController.Scheduler timing=(delay,action)->{keyHandler.postDelayed(action,delay);return ()->keyHandler.removeCallbacks(action);};
        voiceHold=new VoiceHoldController(new VoiceHoldController.Host(){
            private boolean canStartHold(VoiceHoldController.Token token) {
                VoiceHoldController.State state = voiceHold.state();
                return state.token == token && state.phase == VoiceHoldController.Phase.HOLDING &&
                        token.inputSession == inputSession && !password && heldVoice == null &&
                        offlineTask == null && recognizer == null && voiceReview == null;
            }
            public boolean beginVoice(VoiceHoldController.Token token){
                if(BuildConfig.BASIC_TYPING_PREVIEW){toast(PreviewFeatures.VOICE_UNAVAILABLE);return false;}
                if(!canStartHold(token)||!VoiceModels.available(WangshuIme.this)||
                        checkSelfPermission(Manifest.permission.RECORD_AUDIO)!=PackageManager.PERMISSION_GRANTED)return false;
                // Voice takes the next field observation. An older physical
                // press still owns its UP, but must not repeat into this action.
                cursorWatch.repeats = null;
                long epoch=voiceEditEpoch;
                long notice = preeditSelection.noticeRevision();
                long anchors = preeditSelection.voiceAnchorRevision();
                InputConnection editor=getCurrentInputConnection();
                if(!voiceWriteCurrent(epoch,token.inputSession,editor)||!canStartHold(token))return false;
                // Retire an older insertion or undo still reading from this editor.
                epoch=++voiceEditEpoch;
                clearVoiceUndo();
                if(!canStartHold(token)||epoch!=voiceEditEpoch)return false;
                // The initial snapshot can reenter before heldVoice is published.
                HeldVoice capture;
                voiceCommitOwner = editor;
                try {
                    capture = new HeldVoice(token, editor, notice, anchors);
                    // Keep checking through the last lookup before handing off.
                    if (!voiceWriteCurrent(epoch, token.inputSession, editor) || !canStartHold(token)) {
                        capture.task.cancel();
                        return false;
                    }
                    heldVoice = capture;
                } finally {
                    if (voiceCommitOwner == editor) voiceCommitOwner = null;
                }
                capture.task.start();
                return true;
            }
            public void finishVoice(VoiceHoldController.Token token) {
                HeldVoice capture = ownedVoice(token);
                if (capture == null) return;
                // Stop capture before any editor call, even on a slow connection.
                capture.task.finish();
                if (password || voiceConnectionId != null || capture.before == null
                        || capture.before.start != capture.before.end || capture.contextChanged
                        || !capture.owns() || password || voiceConnectionId != null
                        || capture.contextChanged) return;
                // A requested update can be refused, delayed or missing. A matching
                // reply never substitutes for checking the actual editor again.
                try {
                    if (Build.VERSION.SDK_INT >= 33) {
                        capture.connection.requestCursorUpdates(cursorWatch.mode(capture.connection),
                                InputConnection.CURSOR_UPDATE_FILTER_INSERTION_MARKER);
                    } else {
                        capture.connection.requestCursorUpdates(InputConnection.CURSOR_UPDATE_IMMEDIATE);
                    }
                } catch (RuntimeException unsupported) {
                    // The normal commit checks still apply.
                }
            }
            public void cancelVoice(VoiceHoldController.Token token,VoiceHoldController.CancelReason reason){HeldVoice capture=ownedVoice(token);if(capture!=null){heldVoice=null;capture.task.cancel();}}
            public void tapSpace(long input){if(input==inputSession)space();}
            public void commitPreview(VoiceHoldController.Token token,String text,VoiceHoldController.Completion completion){
                HeldVoice capture=ownedVoice(token);
                if(capture==null)return;
                long revision=voiceReviewRevision,selection=emojiSelectionRevision,epoch=voiceEditEpoch;
                heldVoice=null;
                // The controller has already reset. Keep the original connection
                // observable through cancellation and readback until dispatch.
                voiceCommitOwner = capture.connection;
                try {
                    capture.task.cancel();
                    if(!voiceWriteCurrent(epoch,token.inputSession,capture.connection)||revision!=voiceReviewRevision)return;
                    String value=text+(completion.appendNewline()?"\n":"");
                    if(completion.releasedAt==VoiceHoldController.Target.RIGHT_ACTION&&completion.rightAction==VoiceHoldController.RightAction.CUSTOM){showVoiceReview(value,"自定义动作尚未连接，结果保留供核对",capture.connection,token.inputSession,true);return;}
                    String reason=heldVoiceReviewReason(capture);
                    if(!voiceWriteCurrent(epoch,token.inputSession,capture.connection)||revision!=voiceReviewRevision)return;
                    if (reason == null && (!capture.fieldStable.getAsBoolean()
                            || selection != emojiSelectionRevision
                            || !preeditSelection.stableCaretSince(capture.selectionNotice, capture.before.start)
                            || !preeditSelection.stableVoiceAnchorSince(capture.anchorNotice, capture.before.start))) {
                        reason = "录音期间输入位置、选区或组合已变化";
                    }
                    // A new recording may finish while an older editor is still returning.
                    if(reason==null&&voiceCommitInFlight)reason="请核对本次语音的插入位置";
                    if(reason==null)attemptVoiceCommit(value,capture.connection,capture.before,token.inputSession);
                    else showVoiceReview(value,reason,capture.connection,token.inputSession,true);
                } finally {
                    if (voiceCommitOwner == capture.connection) voiceCommitOwner = null;
                }
            }
            public void discardPreview(VoiceHoldController.Token token,VoiceHoldController.CancelReason reason){/* No host text was inserted while held, so no host deletion is authorized. */}
            public void update(VoiceHoldController.State state) {
                // The controller publishes HOLDING before opening the recorder.
                // End this gesture before an overlay or a busy-state redraw can
                // retire the draft. Its original timer and short space taps stay intact.
                if (state.phase == VoiceHoldController.Phase.HOLDING && heldVoice == null && password) {
                    voiceHold.cancel(state.token, VoiceHoldController.CancelReason.START_REJECTED);
                    return;
                }
                if (state.phase == VoiceHoldController.Phase.HOLDING
                        && heldVoice == null && cursorWatch.holding()) {
                    voiceHold.cancel(state.token, VoiceHoldController.CancelReason.START_REJECTED);
                    if (state.token.inputSession == inputSession && cursorWatch.holding())
                        toast("请先核对或取消待输入文字，再开始语音");
                    return;
                }
                if (root == null) return;
                if (state.showVoiceLayer()) showVoiceHold(state);
                else if (voiceOverlay != null) { voiceOverlay = null; rebuild(); }
            }
            public void failed(VoiceHoldController.Token token,String message){if(token.inputSession==inputSession)toast(message);}
        },timing,ViewConfiguration.getLongPressTimeout(),ViewConfiguration.get(this).getScaledTouchSlop());
        loadVoiceHoldSettings();
    }
    private void showVoiceHold(VoiceHoldController.State state){
        if(root==null||inputSurface==null)return;
        if(voiceOverlay==null){
            emojiViewGeneration++; // Replacing the key surface invalidates its queued taps.
            cancelBackspace();if(beforeCaret!=null)beforeCaret.invalidate();inputSurface.spaceKey(null);inputSurface.backspaceKey(null);root.removeAllViews();composition=null;candidates=null;voiceReviewPanel=null;
            boolean dark=(getResources().getConfiguration().uiMode&android.content.res.Configuration.UI_MODE_NIGHT_MASK)==android.content.res.Configuration.UI_MODE_NIGHT_YES;
            voiceOverlay=new VoiceHoldOverlay(this,new VoiceHoldOverlay.Palette(getColor(R.color.paper),getColor(R.color.surface),getColor(R.color.ink),getColor(R.color.muted),getColor(R.color.selected),dark?Color.rgb(244,147,147):Color.rgb(177,48,48)),compact());
            voiceOverlay.setContentDescription("按住空格本地语音；文字仅在本次预览中");
            landscapeViewport.setVoiceLayer(voiceOverlay);
            voiceOverlay.coordinateSpace(inputSurface,(token,left,right)->voiceHold.targets(token,left,right));voiceOverlay.waitingCancel(token->voiceHold.cancel(token,VoiceHoldController.CancelReason.USER_ABORT));
            inputSurface.voiceLayer(voiceOverlay);
        }
        voiceOverlay.setState(state);
    }
    private String heldVoiceReviewReason(HeldVoice capture){
        if(capture.contextChanged)return "录音期间输入位置或选区已变化";
        if(!capture.composing.isEmpty()||buffer.length()>0)return "请先结束拼音组合";
        SplitSelection.Snapshot before=capture.before;
        if(before==null)return "录音开始时无法核对编辑器文字与选区";
        SplitSelection.Snapshot after=voiceSnapshot(capture.connection);
        if(after==null)return "松手后无法核对编辑器文字与选区";
        if(!sameVoiceSnapshot(before,after))return "录音前后的文字或选区不同";
        if(before.start!=before.end)return "请先将选区收为光标";
        return null;
    }
    /** Null means the host did not expose a bounded, complete, Unicode-boundary-safe snapshot. */
    private SplitSelection.Snapshot voiceSnapshot(InputConnection editor) {
        int session = inputSession;
        if (password || !VoiceEditChannel.fieldAvailable(voiceConnectionId)
                || (voiceConnectionId == null && preeditSelection.voiceComposition(session))) return null;
        SplitSelection.Snapshot snapshot = writableSnapshot(editor);
        if (session != inputSession || password
                || (voiceConnectionId == null && preeditSelection.voiceComposition(session))) return null;
        return snapshot;
    }
    private boolean hostReportsComposing() {
        // Anchors and partial or reversed ranges also veto an insertion.
        // Only an explicit end notice or a new session clears that evidence.
        return (hostComposing && composingSession == inputSession)
                || preeditSelection.voiceComposition(inputSession);
    }
    private SplitSelection.Snapshot writableSnapshot(InputConnection editor) {
        if (hostReportsComposing()) return null;
        SplitSelection.Snapshot snapshot = connectionSnapshot(editor, true);
        // Some hosts return plain text despite the styled request.
        return hostReportsComposing() ? null : snapshot;
    }
    static SplitSelection.Snapshot connectionSnapshot(InputConnection editor){
        return connectionSnapshot(editor,false);
    }
    private static SplitSelection.Snapshot connectionSnapshot(InputConnection editor,boolean rejectComposing,boolean... unsafeBoundary){
        if(editor==null)return null;
        try{
            final int maxUnits=32768;
            ExtractedTextRequest request=new ExtractedTextRequest();
            // Reserve a whole surrogate pair beyond the accepted length.
            request.hintMaxChars=maxUnits+2;
            request.hintMaxLines=maxUnits+1;
            if(rejectComposing)request.flags=InputConnection.GET_TEXT_WITH_STYLES;
            ExtractedText x=editor.getExtractedText(request,0);
            if (x == null || x.startOffset != 0 || x.partialStartOffset != -1) return null;
            CharSequence value = x.text;
            int start = x.selectionStart, end = x.selectionEnd;
            if (value == null || value.length() > maxUnits) return null;
            if (rejectComposing && voiceComposingSpan(value)) return null;
            // A complete but unsafe selection must not fall back to an editor
            // that provides no surrounding text. Only initial preedit asks for this.
            if(unsafeBoundary.length!=0)unsafeBoundary[0]=true;
            String text = value.toString();
            if (text.length() > maxUnits || start < 0 || end < 0 || start > text.length() ||
                    end > text.length() || !EditorActions.validUtf16(text)) return null;
            GraphemeMap boundary = new GraphemeMap(text);
            if(!boundary.isBoundary(start)||!boundary.isBoundary(end))return null;
            if(unsafeBoundary.length!=0)unsafeBoundary[0]=false;
            return new SplitSelection.Snapshot(text,start,end);
        }catch(RuntimeException unavailable){return null;}
    }
    static boolean sameVoiceSnapshot(SplitSelection.Snapshot first,SplitSelection.Snapshot second){return first!=null&&second!=null&&first.start==second.start&&first.end==second.end&&first.text.equals(second.text);}
    static boolean voiceCommitVisible(SplitSelection.Snapshot before,String text,SplitSelection.Snapshot actual){
        if(before==null||actual==null||text==null||before.start!=before.end)return false;
        int caret=before.start+text.length();
        return actual.start==caret&&actual.end==caret&&actual.text.equals(before.text.substring(0,before.start)+text+before.text.substring(before.end));
    }
    // Driver cleanup can report after the input surface has retired. Keep
    // this one fixed safety signal independent of transcript and edit rights.
    private void warnCaptureCleanup(long sequence, long session, InputConnection original) {
        if (sequence != voiceCaptureSequence || password) return;
        if (session == inputSession) {
            if (!voiceScope(session, original, false) || sequence != voiceCaptureSequence) return;
        } else {
            // No editor lookup, cancellation or view refresh across sessions.
            if (isInputViewShown() || password || sequence != voiceCaptureSequence || toolbarOpening != null
                    || heldVoice != null || toolbarVoice != null || offlineTask != null
                    || recognizer != null || voiceReview != null) return;
        }
        toast("录音停止或资源释放未确认，请核对麦克风指示");
    }

    private boolean voiceScope(long session, InputConnection editor, boolean requireVisible) {
        EntryField field = voiceField;
        if (editor == null || session != inputSession || password || field == null) return false;
        if (requireVisible && !isInputViewShown()) {
            cancelVoice();
            return false;
        }
        long revision = voiceReviewRevision;
        long epoch = voiceEditEpoch;
        // The connection and field are supplied separately. A getter may
        // return its entry value even after focus changed inside that call.
        // Confirm the pair before using it. Never retry a mismatch or read
        // more document text, and never cancel a successor's work.
        for (int observation = 0; observation < 2; observation++) {
            InputConnection current = getCurrentInputConnection();
            if (session != inputSession || password || field != voiceField
                    || revision != voiceReviewRevision || epoch != voiceEditEpoch) return false;
            // A manual insert can already have reached the editor when the
            // connection changes. Retire that review before another lookup
            // can run its old button, even if the original connection returns.
            if (current != editor && voiceReview != null
                    && reviewConnection == editor && reviewSession == session) {
                cancelVoice();
                return false;
            }
            EditorInfo info = getCurrentInputEditorInfo();
            if (session != inputSession || password || field != voiceField
                    || revision != voiceReviewRevision || epoch != voiceEditEpoch) return false;
            if (!field.matches(info)
                    || !java.util.Objects.equals(voiceConnectionId, VoiceEditChannel.connection(info))) {
                // An observed change permanently retires this voice target. Even
                // if the metadata changes back, only onStartInput may bind again.
                voiceField = null;
                voiceConnectionId = null;
                cancelVoice();
                return false;
            }
            if (current != editor) return false;
        }
        // Visibility may change inside the host lookup, before onWindowHidden.
        // Retire the original action so a later show cannot revive its button.
        if (requireVisible && !isInputViewShown()) {
            cancelVoice();
            return false;
        }
        return true;
    }
    private boolean voiceWriteCurrent(long epoch,long session,InputConnection editor){
        return epoch==voiceEditEpoch&&voiceScope(session, editor, true)&&epoch==voiceEditEpoch;
    }
    private boolean voiceResultCurrent(InputConnection editor,long session,long revision,long epoch){
        return revision==voiceReviewRevision&&voiceWriteCurrent(epoch,session,editor)&&revision==voiceReviewRevision;
    }
    private void showVoiceReview(String text,String reason,InputConnection editor,long session,boolean allowInsert){
        if(text==null||text.isEmpty()||!voiceResultCurrent(editor,session,voiceReviewRevision,voiceEditEpoch))return;
        if (!EditorActions.validUtf16(text)) {
            toast("语音结果中有不完整的字符，请重试");
            return;
        }
        voiceReviewRevision++;
        if (allowInsert && !VoiceEditChannel.fieldAvailable(voiceConnectionId)) {
            allowInsert = false;
            reason = "输入连接已结束，请复制本次结果";
        }
        // A newer review supersedes any older read still on the stack.
        voiceCommitOwner = null;
        voiceReview=text;voiceReviewReason=reason;reviewConnection=editor;reviewSession=(int)session;
        reviewCanInsert=allowInsert;
        rebuild();
    }
    private void attemptVoiceCommit(String text,InputConnection editor,SplitSelection.Snapshot expected,long session){
        dispatchVoiceCommit(text,editor,expected,session,voiceReviewRevision,false);
    }
    private void dispatchVoiceCommit(String text,InputConnection editor,SplitSelection.Snapshot expected,
                                     long session,long revision,boolean manual){
        if(voiceCommitInFlight || text == null || text.isEmpty())return;
        BooleanSupplier fieldStable = VoiceEditChannel.unchangedField(voiceConnectionId);
        voiceCommitInFlight=true;
        voiceCommitOwner=editor;
        long notice = preeditSelection.noticeRevision();
        long anchors = preeditSelection.voiceAnchorRevision();
        long epoch=voiceEditEpoch;
        boolean dispatched=false;
        try{
            if(!voiceResultCurrent(editor,session,revision,epoch))return;
            if (!EditorActions.validUtf16(text)) {
                toast("语音结果中有不完整的字符，请重试");
                return;
            }
            long selection=emojiSelectionRevision;
            SplitSelection.Snapshot before=buffer.length()==0?voiceSnapshot(editor):null;
            if(!voiceResultCurrent(editor,session,revision,epoch))return;
            // A private connection may close while EditorInfo still holds its old ID.
            // Do not finish composition on that link or issue a fresh insert button.
            if (!fieldStable.getAsBoolean()) {
                showVoiceReview(text,"输入框已变化，请确认后插入",editor,session,true);
                return;
            }
            if(manual)expected=before;
            if(selection!=emojiSelectionRevision||buffer.length()>0||hostReportsComposing()||expected==null
                    ||expected.start!=expected.end||!sameVoiceSnapshot(expected,before)
                    || !preeditSelection.stableCaretSince(notice, expected.start)
                    || !preeditSelection.stableVoiceAnchorSince(anchors, expected.start)){
                if(manual)toast("请先结束拼音并将选区收为光标；结果仍保留，可选择复制");
                else showVoiceReview(text,"请先确认输入位置并结束拼音组合",editor,session,true);
                return;
            }
            if(text.length()>32768-expected.text.length()){
                showVoiceReview(text,"结果超出安全编辑范围，请选择复制后分段使用",editor,session,false);
                return;
            }
            // An initially valid caret can disappear when the first or last
            // character joins existing text. Check both seams before any edit.
            String proposed = expected.text.substring(0, expected.start) + text
                    + expected.text.substring(expected.start);
            GraphemeMap seams = new GraphemeMap(proposed);
            if (!seams.isBoundary(expected.start) || !seams.isBoundary(expected.start + text.length())) {
                showVoiceReview(text,"插入会与相邻字符合并，请移动光标后再试",editor,session,true);
                return;
            }
            boolean finished=editor.finishComposingText();
            if(!voiceResultCurrent(editor,session,revision,epoch))return;
            SplitSelection.Snapshot ready=finished?voiceSnapshot(editor):null;
            // Reading the old connection can deliver a newer field or selection callback.
            if(!voiceResultCurrent(editor,session,revision,epoch))return;
            if(selection!=emojiSelectionRevision||buffer.length()>0||hostReportsComposing()||!sameVoiceSnapshot(expected,ready)
                    || !preeditSelection.stableCaretSince(notice, expected.start)
                    || !preeditSelection.stableVoiceAnchorSince(anchors, expected.start)){
                showVoiceReview(text,"编辑器状态变化，结果保留供核对",editor,session,true);
                return;
            }
            if (!fieldStable.getAsBoolean()) {
                showVoiceReview(text,"输入框已变化，请确认后插入",editor,session,true);
                return;
            }
            if (voiceConnectionId == null) {
                // Own fields check the entire document synchronously at the receiver.
                // For an ordinary field, reject a contradictory local position before
                // commitText can replace a selection hidden by stale extracted text.
                BooleanSupplier current = () -> voiceResultCurrent(editor,session,revision,epoch)
                        && voiceCommitInFlight && voiceCommitOwner == editor
                        && selection == emojiSelectionRevision && buffer.length() == 0
                        && !hostReportsComposing() && preeditSelection.stableCaretSince(notice, ready.start)
                        && preeditSelection.stableVoiceAnchorSince(anchors, ready.start);
                VoiceCommitUndo.InsertionPoint point = new VoiceCommitUndo.InsertionPoint(ready);
                boolean matches = current.getAsBoolean();
                if (matches && Build.VERSION.SDK_INT >= 31) {
                    SurroundingText window = editor.getSurroundingText(point.before(), point.after(),
                            InputConnection.GET_TEXT_WITH_STYLES);
                    if (window != null) {
                        matches = point.matchesPosition(window.getText(), window.getSelectionStart(),
                                window.getSelectionEnd(), window.getOffset())
                                && !voiceComposingSpan(window.getText());
                    }
                }
                if (matches) {
                    matches = current.getAsBoolean()
                            && point.matchesLeft(voiceNeighbor(editor, point.leftRequest(), true))
                            && current.getAsBoolean()
                            && point.matchesRight(voiceNeighbor(editor, point.rightRequest(), false));
                }
                if (matches && current.getAsBoolean()) {
                    CharSequence active = editor.getSelectedText(0);
                    matches = (active == null || active.length() == 0) && current.getAsBoolean();
                } else {
                    matches = false;
                }
                if (!matches) {
                    if (voiceResultCurrent(editor,session,revision,epoch)) {
                        showVoiceReview(text,"输入位置有变化，请确认后插入",editor,session,true);
                    }
                    return;
                }
            }
            dispatched=true;
            int destination = expected.start + text.length();
            String receipt = voiceConnectionId == null || text.isEmpty() ? null
                    : VoiceEditChannel.issue(voiceConnectionId, expected.start);
            boolean accepted;
            if (receipt == null) {
                preeditSelection.voiceOrigin(expected.start);
                pendingVoiceCaret = destination;
                accepted = editor.commitText(text, 1);
            } else {
                accepted = VoiceEditChannel.send(editor, receipt, text, ready, () -> {
                    if (!isInputViewShown() || !fieldStable.getAsBoolean() || !voiceCommitInFlight
                            || inputSession != session || password
                            || voiceReviewRevision != revision || voiceEditEpoch != epoch
                            || emojiSelectionRevision != selection
                            || !preeditSelection.stableCaretSince(notice, ready.start)
                            || buffer.length() != 0 || hostReportsComposing()) return false;
                    // Only the editor's synchronous claim starts the write.
                    // Before that point a duplicate notice refers to the old caret.
                    pendingVoiceCaret = destination;
                    return true;
                });
            }
            if(!voiceResultCurrent(editor,session,revision,epoch))return;
            // A host can acknowledge asynchronously or return a misleading bool.
            // Retain an explicit copy path unless the actual resulting text and
            // caret match. Never offer a blind second insertion after dispatch.
            long postWriteSelection=emojiSelectionRevision;
            SplitSelection.Snapshot after=accepted?voiceSnapshot(editor):null;
            if(!voiceResultCurrent(editor,session,revision,epoch))return;
            if(!voiceCommitVisible(expected,text,after)){showVoiceReview(text,"插入请求已发出，结果暂无法核实；请核对原文，可复制本次结果",editor,session,false);return;}
            GraphemeMap boundary = new GraphemeMap(after.text);
            if(pendingVoiceCaret >= 0 && postWriteSelection==emojiSelectionRevision&&!hostReportsComposing()
                    &&!text.isEmpty()&&boundary.isBoundary(expected.start)){
                VoiceCommitUndo undo = new VoiceCommitUndo(expected, after, editor, session, receipt);
                BooleanSupplier stable = () -> voiceResultCurrent(editor, session, revision, epoch)
                        && pendingVoiceCaret >= 0 && postWriteSelection == emojiSelectionRevision
                        && buffer.length() == 0 && !hostReportsComposing();
                boolean verified = verifyVoiceTarget(undo, editor, stable, false);
                // A query can reenter, retire this session, or publish another review.
                if (!voiceResultCurrent(editor, session, revision, epoch)) return;
                if (verified && pendingVoiceCaret >= 0 && postWriteSelection == emojiSelectionRevision
                        && buffer.length() == 0 && !hostReportsComposing()) {
                    voiceUndo = undo;
                }
            }
            voiceReviewRevision++;
            voiceReview=null;voiceReviewReason="";reviewConnection=null;reviewSession=-1;rebuild();
        }catch(RuntimeException refused){
            if(voiceResultCurrent(editor,session,revision,epoch)){
                String reason=dispatched?"编辑器未确认插入，请核对原文后选择复制":"编辑器暂不可用，结果保留供核对";
                showVoiceReview(text,reason,editor,session,!dispatched);
            }
        }finally{
            pendingVoiceCaret = -1;
            preeditSelection.voiceOrigin(-1);
            voiceCommitOwner=null;
            voiceCommitInFlight=false;
        }
    }
    private void insertVoiceReview(long revision){
        if(voiceCommitInFlight||revision!=voiceReviewRevision)return;
        String text=voiceReview;
        InputConnection editor=reviewConnection;
        int session=reviewSession;
        if(text==null||!reviewCanInsert)return;
        dispatchVoiceCommit(text,editor,null,session,revision,true);
    }
    private void copyVoiceReview(long revision){
        if(revision!=voiceReviewRevision||voiceReview==null||clipboardManager==null)return;
        InputConnection editor=reviewConnection;
        int session=reviewSession;
        long epoch=voiceEditEpoch;
        String text=voiceReview;
        try{
            if(!voiceResultCurrent(editor,session,revision,epoch))return;
            ClipData clip=ClipData.newPlainText("语音识别结果",text);
            PersistableBundle flags=new PersistableBundle();
            flags.putBoolean("android.content.extra.IS_SENSITIVE",true);
            clip.getDescription().setExtras(flags);
            if(!voiceResultCurrent(editor,session,revision,epoch))return;
            clipboardManager.setPrimaryClip(clip);
            toast("已复制本次结果，未自动写入编辑器");
        }catch(RuntimeException unavailable){toast("系统剪贴板暂不可用，本次结果仍保留");}
    }
    /** Freeze the explicit voice-output setting for this recording, independent of keyboard panels. */
    private VoiceResultPolicy captureVoiceResultPolicy(){
        try{return VoiceResultPolicy.fromSetting(getSharedPreferences("keyboard",0).getInt("voiceOutputMode",0));}
        catch(ClassCastException invalid){return VoiceResultPolicy.RAW;}
    }
    private String formatVoiceResult(VoiceResultPolicy policy,String raw){return policy.apply(raw,DataFiles.ready,text->NativeBridge.voiceMath(text));}
    // A focus notification can run inside the first connection lookup.
    // Latch whichever observation arrives first, then require agreement.
    private static final class ToolbarOpening {
        private InputConnection owner;
        private boolean cancelled;

        boolean matches(InputConnection current) {
            if (owner == null) owner = current;
            return !cancelled && current != null && owner == current;
        }
    }

    private static final class ToolbarVoice {
        final InputConnection connection;
        final int session;
        final VoiceResultPolicy policy;
        String status = "";
        String preview = "";
        boolean finishing;
        Runnable deadline;

        ToolbarVoice(InputConnection connection,int session,VoiceResultPolicy policy){
            this.connection=connection;
            this.session=session;
            this.policy=policy;
        }
    }

    private boolean toolbarVoiceCurrent(ToolbarVoice capture){
        return capture!=null&&toolbarVoice==capture&&voiceScope(capture.session, capture.connection, true)
                &&isInputViewShown()&&toolbarVoice==capture;
    }
    private boolean acceptToolbarVoice(ToolbarVoice capture){
        if(toolbarVoiceCurrent(capture))return true;
        if(capture!=null&&toolbarVoice==capture)cancelVoice();
        return false;
    }

    private void startVoice(){
        if(BuildConfig.BASIC_TYPING_PREVIEW){toast(PreviewFeatures.VOICE_UNAVAILABLE);return;}
        if (toolbarOpening != null || !isInputViewShown() || password) return;
        cancelHoldForOtherInput();
        if(recognizer!=null){cancelVoice();return;}
        if(offlineTask!=null){
            ToolbarVoice capture=toolbarVoice;
            if(!acceptToolbarVoice(capture)||capture.finishing)return;
            capture.finishing=true;
            capture.preview="";
            voiceState="已请求停止录音，等待结果…";
            try{offlineTask.finish();}
            catch(RuntimeException unavailable){failToolbarVoice(capture,"无法确认本地录音结束，请核对麦克风指示");return;}
            if(toolbarVoice==capture){
                voiceToolState("等待结果…",ToolbarIcon.Kind.BUSY);
                refreshCompositionStatus();
            }
            return;
        }
        if(toolbarVoice!=null){cancelVoice();return;}
        // A queued toolbar action can outlive the toolbar. Never block Stop.
        if (cursorWatch.holding()) {
            toast("请先核对或取消待输入文字，再开始语音");
            return;
        }

        // As for hold-to-talk, retire repeats before the first host lookup.
        cursorWatch.repeats = null;
        ToolbarOpening opening = new ToolbarOpening();
        toolbarOpening = opening;
        ToolbarVoice capture;
        boolean bundled;
        try {
            int session = inputSession;
            long epoch = voiceEditEpoch;
            long sequence = voiceCaptureSequence;
            long review = voiceReviewRevision;
            boolean replacingReview = voiceReview != null;
            InputConnection editor = getCurrentInputConnection();
            if (!opening.matches(editor) || !voiceWriteCurrent(epoch, session, editor)) return;
            bundled = VoiceModels.available(this);
            // The isolated lab build measures its own recognizer only. Even
            // probing Android's service would violate that routing boundary.
            if (!bundled && BuildConfig.DEV_XASR) {
                if (voiceWriteCurrent(epoch, session, editor) && !opening.cancelled
                        && review == voiceReviewRevision && sequence == voiceCaptureSequence) {
                    toast("X-ASR 研发语音包未就绪，请在本应用中核对模型");
                }
                return;
            }
            if (!bundled && (Build.VERSION.SDK_INT < 31
                    || !SpeechRecognizer.isOnDeviceRecognitionAvailable(this))) {
                if (!voiceWriteCurrent(epoch, session, editor)) return;
                toast("请先在设置导入离线中文语音包；当前不录音、不转云");
                startActivity(new Intent(this, SettingsActivity.class).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK));
                return;
            }
            if (checkSelfPermission(Manifest.permission.RECORD_AUDIO) != PackageManager.PERMISSION_GRANTED) {
                if (!voiceWriteCurrent(epoch, session, editor)) return;
                toast("请在望舒输入法设置中允许本地语音权限");
                startActivity(new Intent(this, SettingsActivity.class).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK));
                return;
            }
            // Finishing local pinyin can itself cause a selection or input lifecycle callback.
            if (!voiceWriteCurrent(epoch, session, editor) || review != voiceReviewRevision
                    || !finishRaw() || opening.cancelled) return;
            // finishRaw can retire the previous review. A fresh review or
            // cancellation of the opening request must win instead.
            if (review != voiceReviewRevision && (!replacingReview || voiceReview != null
                    || voiceReviewRevision != review + 1)) return;
            review = voiceReviewRevision;
            epoch = voiceEditEpoch;
            VoiceResultPolicy policy=captureVoiceResultPolicy();
            if (!voiceWriteCurrent(epoch, session, editor) || opening.cancelled
                    || review != voiceReviewRevision || sequence != voiceCaptureSequence
                    || toolbarVoice != null) return;

            capture = new ToolbarVoice(editor,session,policy);
            voiceCaptureSequence++;
            toolbarVoice = capture;
        } finally {
            toolbarOpening = null;
        }
        if(bundled)startBundledVoice(capture);
        else startDeviceVoice(capture);
    }

    private void startBundledVoice(ToolbarVoice capture){
        final long captureSequence=voiceCaptureSequence;
        voiceState="正在准备本地语音…";
        capture.status=voiceState;
        try{
            OfflineVoice.Task created=new OfflineVoice.Task(this,new OfflineVoice.Listener(){
                private boolean warningHandled;
                public void state(String text){
                    if(!acceptToolbarVoice(capture)||capture.finishing)return;
                    capture.status=text;
                    if(!capture.preview.isEmpty())return;
                    voiceState=text;
                    refreshCompositionStatus();
                }
                public void partial(String text){
                    if(!acceptToolbarVoice(capture)||capture.finishing)return;
                    capture.preview=text==null?"":text;
                    voiceState=capture.preview.isEmpty()?capture.status:capture.preview;
                    refreshCompositionStatus();
                }
                public void result(String text){completeToolbarVoice(capture,text);}
                public void failure(String text){failToolbarVoice(capture,text);}
                public void captureWarning(){
                    if (warningHandled) return;
                    warningHandled = true;
                    if (captureSequence != voiceCaptureSequence || password) return;
                    if (capture.session == inputSession && toolbarVoice == capture) cancelVoice();
                    warnCaptureCleanup(captureSequence, capture.session, capture.connection);
                }
            });
            if(!acceptToolbarVoice(capture))return;
            offlineTask=created;
            created.start();
        }catch(RuntimeException unavailable){
            failToolbarVoice(capture,"本地语音无法启动，键盘输入仍可用");
            return;
        }
        if(toolbarVoice==capture)rebuild();
    }

    private void startDeviceVoice(ToolbarVoice capture){
        if(BuildConfig.DEV_XASR){
            failToolbarVoice(capture,"X-ASR 研发版仅使用本应用内的语音模型");
            return;
        }
        if(Build.VERSION.SDK_INT<31){
            failToolbarVoice(capture,"当前 Android 版本不支持设备端语音，请导入离线语音包");
            return;
        }
        try{
            SpeechRecognizer created=SpeechRecognizer.createOnDeviceSpeechRecognizer(this);
            if(!acceptToolbarVoice(capture)){
                if(!releaseDeviceRecognizer(created,false))toast("设备端识别器释放未确认，请核对麦克风指示");
                return;
            }
            recognizer=created;
            capture.status="正在准备设备端中文听写…";
            voiceState=capture.status;
            voiceToolState("取消设备端中文听写",ToolbarIcon.Kind.STOP);
            refreshCompositionStatus();
            if(!acceptToolbarVoice(capture))return;
            created.setRecognitionListener(new RecognitionListener(){
                private String first(Bundle bundle){
                    ArrayList<String> values=bundle==null?null
                            :bundle.getStringArrayList(SpeechRecognizer.RESULTS_RECOGNITION);
                    if(values==null||values.isEmpty())return "";
                    String value=values.get(0);
                    return value!=null&&EditorActions.validUtf16(value)?value:"";
                }
                private void preview(String value){
                    if(!acceptToolbarVoice(capture)||capture.finishing)return;
                    capture.preview=value;
                    voiceState=value.isEmpty()?capture.status:value;
                    refreshCompositionStatus();
                }
                public void onReadyForSpeech(Bundle b){
                    if(!acceptToolbarVoice(capture)||capture.finishing)return;
                    capture.status=capture.policy==VoiceResultPolicy.MATH_SYMBOLS
                            ?"设备端中文 · 数学语音聆听中":"设备端中文 · 聆听中";
                    if(capture.preview.isEmpty())preview("");
                }
                public void onBeginningOfSpeech(){}
                public void onRmsChanged(float f){}
                public void onBufferReceived(byte[] b){}
                public void onEndOfSpeech(){
                    if(!acceptToolbarVoice(capture)||capture.finishing)return;
                    capture.finishing=true;
                    capture.preview="";
                    voiceState="设备端中文 · 等待结果…";
                    refreshCompositionStatus();
                }
                public void onError(int error){failToolbarVoice(capture,"设备端识别未完成（"+error+"），未转云");}
                public void onResults(Bundle b){
                    if(!acceptToolbarVoice(capture))return;
                    String value;
                    try{value=first(b);}
                    catch(RuntimeException unavailable){
                        failToolbarVoice(capture,"设备端结果无法读取，本次未提交");
                        return;
                    }
                    completeToolbarVoice(capture,value);
                }
                public void onPartialResults(Bundle b){
                    if(!acceptToolbarVoice(capture)||capture.finishing)return;
                    String value;
                    try{value=first(b);}
                    catch(RuntimeException unavailable){value="";}
                    // A partial is display-only, including when the final is empty.
                    preview(value);
                }
                public void onEvent(int type,Bundle b){}
            });
            Intent request=new Intent(RecognizerIntent.ACTION_RECOGNIZE_SPEECH);
            request.putExtra(RecognizerIntent.EXTRA_LANGUAGE,"zh-CN");
            request.putExtra(RecognizerIntent.EXTRA_LANGUAGE_MODEL,RecognizerIntent.LANGUAGE_MODEL_FREE_FORM);
            request.putExtra(RecognizerIntent.EXTRA_PREFER_OFFLINE,true);
            request.putExtra(RecognizerIntent.EXTRA_PARTIAL_RESULTS,true);
            if(!acceptToolbarVoice(capture))return;
            // Bound a missing service callback by the same 30 s budget as local capture.
            capture.deadline=()->failToolbarVoice(capture,"设备端中文听写超时，本次未提交");
            if(!keyHandler.postDelayed(capture.deadline,30_000)){
                failToolbarVoice(capture,"无法确认听写时限，本次未启动");
                return;
            }
            if(acceptToolbarVoice(capture))created.startListening(request);
        }catch(RuntimeException unavailable){
            failToolbarVoice(capture,"设备端语音不可用，键盘输入仍可用");
        }
    }

    private void failToolbarVoice(ToolbarVoice capture,String message){
        if(!acceptToolbarVoice(capture))return;
        cancelVoice();
        if(toolbarVoice==null&&voiceReview==null)toast(message);
    }

    private void completeToolbarVoice(ToolbarVoice capture,String raw){
        if(!acceptToolbarVoice(capture))return;
        String text;
        try{text=raw==null||raw.isEmpty()?"":formatVoiceResult(capture.policy,raw);}
        catch(RuntimeException|LinkageError unavailable){failToolbarVoice(capture,"无法生成本次语音结果");return;}
        if(!acceptToolbarVoice(capture))return;

        if(capture.deadline!=null)keyHandler.removeCallbacks(capture.deadline);
        long revision=voiceReviewRevision,epoch=voiceEditEpoch;
        toolbarVoice=null;
        offlineTask=null;
        voiceState="";
        SpeechRecognizer device=recognizer;
        recognizer=null;
        // The handles have been detached so late callbacks cannot reacquire
        // the recording. Keep its editor visible until review is published.
        voiceCommitOwner = capture.connection;
        try {
            boolean released = releaseDeviceRecognizer(device, false);
            boolean current = isInputViewShown()
                    && voiceResultCurrent(capture.connection, capture.session, revision, epoch)
                    && isInputViewShown();
            if (toolbarVoice != null || revision != voiceReviewRevision || epoch != voiceEditEpoch) return;

            if (!released) toast("设备端识别器释放未确认，请核对麦克风指示");
            else if (current && !text.isEmpty()) {
                showVoiceReview(text, "请核对识别文字后插入", capture.connection, capture.session, true);
                return;
            } else if (current) toast("没有识别到文字");
            rebuild();
        } finally {
            if (voiceCommitOwner == capture.connection) voiceCommitOwner = null;
        }
    }

    private boolean releaseDeviceRecognizer(SpeechRecognizer device,boolean cancel){
        if(device==null)return true;
        boolean confirmed=true;
        if(cancel){
            try{device.cancel();}
            catch(RuntimeException unavailable){confirmed=false;}
        }
        try{device.destroy();}
        catch(RuntimeException unavailable){confirmed=false;}
        return confirmed;
    }

    private void cancelVoice(){
        voiceCommitOwner = null;
        long revision=++voiceReviewRevision;
        if(toolbarVoice!=null&&toolbarVoice.deadline!=null)keyHandler.removeCallbacks(toolbarVoice.deadline);
        toolbarVoice=null;
        HeldVoice held=heldVoice;
        OfflineVoice.Task task=offlineTask;
        SpeechRecognizer device=recognizer;
        heldVoice=null;
        offlineTask=null;
        recognizer=null;
        voiceReview=null;
        voiceReviewReason="";
        reviewConnection=null;
        reviewSession=-1;
        reviewCanInsert=true;
        voiceState="";
        if(voiceReviewPanel!=null)voiceReviewPanel.setVisibility(View.GONE);
        // Retire all handles before cancellation can deliver a synchronous callback.
        cancelHoldForOtherInput();
        boolean confirmed=true;
        try{if(held!=null)held.task.cancel();}
        catch(RuntimeException unavailable){confirmed=false;}
        try{if(task!=null)task.cancel();}
        catch(RuntimeException unavailable){confirmed=false;}
        confirmed=releaseDeviceRecognizer(device,true)&&confirmed;
        if(revision!=voiceReviewRevision||toolbarVoice!=null)return;
        voiceToolState("语音",ToolbarIcon.Kind.MICROPHONE);
        refreshCompositionStatus();
        if(!confirmed)toast("录音停止或资源释放未确认，请核对麦克风指示");
    }
    private void toast(String value){Toast.makeText(this,value,Toast.LENGTH_LONG).show();}
}
