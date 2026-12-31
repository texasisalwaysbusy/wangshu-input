# Chromium snapshot / local preedit host regressions

Run with existing tools only:

    python3 android/host-tests/chromium-editor-20261104/run.py PROJECT NEW_OUTPUT_DIRECTORY

Use the current contract with `--require-position --require-editable-draft --require-opaque-delete`
in that order. Use `--require-delete-signals` in a separate output for the
focused stale deletion suite. The historical no-flag, position-only and draft
ownership checks retain their original expectations, including known conflicts
when independent editor positions are unavailable.

Use separate output directories for the editing controls below. Each pair
of synthetic fields can share text, positions and editor metadata.

- `--require-key-delete` covers hardware DEL, repeat and dispatched clicks.
- `--require-panel-keys` exercises the editing listener, including reverse
  selection, forward delete and menu dispatch. Only fake command IDs are
  recorded. There is no system clipboard access.
- `--require-drag-keys` exercises individual steps of a cursor drag, including
  release, cancellation and a return to the first field. The timer, view and
  pointer events are simulated.
- `--require-drag-touch` checks contact identity, extra pointers, duplicate
  delivery, late events and recovery on the next contact.
- `--require-slide-receipts` checks the original selection and the host reply
  before a prefix deletion and its one-use undo.

Run `--require-mixed-digits` separately for the 34 soft-key cases. In an
active English segment, 123 keeps the pending text local. ABC returns to
letters, 结束英段 resumes pinyin, and confirmation can replace the original
selection once. An editor change retires the old composition. The fixture
uses the actual panel actions with synthetic containers, a simple backspace
tap and a supplied candidate. It does not measure layout, touch dispatch,
dictionary ranking or real editor behavior.

This compiles the actual EditorActions, BeforeCaretEditor, BackspaceGesture,
PendingTextCommit, SplitSelection, MixedComposition, FuzzyPinyin and EnterPolicy
classes. It extracts the selected production WangshuIme method bodies unchanged,
including key/space/Enter/punctuation, captured TextWrite and CandidateClick
bindings, commits, selection updates, and start/finish/hide lifecycle methods.
The service/UI/dictionary result and InputConnection are explicit synthetic
boundaries. A Java regex `\X` adapter substitutes for the shared Unicode index. Receipts hash all
source methods and tests. The Android framework, Binder, Chrome, APK, real device,
microphone, screen layout and native segmentation are NOT_RUN.

The Chromium-shaped full snapshot uses partialStartOffset=-1 and a nonnegative
partialEndOffset, with the latter equal to the text length. Android documents the
first field as the full/delta discriminator; Chromium sets the second field to
length even for the full snapshot:

- https://developer.android.com/reference/android/view/inputmethod/ExtractedText#partialStartOffset
- https://raw.githubusercontent.com/chromium/chromium/main/content/public/android/java/src/org/chromium/content/browser/input/ThreadedInputConnection.java

The synthetic failures on the old source establish defective source paths, not
an independent reproduction of a particular phone report. That report did not
include the Chrome version or native ExtractedText/callback traces.

Local preedit now remains in the keyboard's composition/candidate strip. It is
committed once after explicit candidate/Space/Enter/raw confirmation. Punctuation
confirms the candidate once and then inserts punctuation once. Backspace/Escape,
field transition, hide and finish do not retract host text, because raw preedit
never entered the host. A selected host range is therefore preserved until a
nonempty confirmation replaces it. Own synchronous commit notifications are
separate from external caret moves. Delayed notifications are ignored only when a bounded current readback still
matches the captured text and selection. The original owner/session/raw input
and snapshot identity are checked again after that read. Changed or unavailable
state drops only local pending text; readback reentry cannot clear newer state.

Existing instrumentation source expectations were updated for local preedit.
Those suites were not executed. Historical evidence is not upgraded by changing
test source, and the old source remains in the delivery baseline.
