    static bool batchShortcut() {
        return ctrl() && shift() && !(GetKeyState(VK_MENU) & 0x8000);
    }

    bool batchVisible() const {
        return !clipboardPanel && hostShowsOwnUI && !(activationFlags & TF_TMAE_UIELEMENTENABLEDONLY);
    }

    bool batchCurrent(ITfContext* context, unsigned long long stamp, unsigned long long epoch) {
        return !editNotificationDepth && batchVisible() && backspaceCurrent(context, stamp, epoch, StatusCheck::RequireSuccess) && batchVisible();
    }

    bool batchSnapshotCurrent(const BatchDelete& op) const {
        return op.statusRevision == batchStatusRevision && op.transaction == transactionRevision;
    }

    // RequestEditSession can deliver the enclosing transaction's start
    // before our callback. A complete extra transaction, or an end alone,
    // cannot belong to this entry. Never use this to grant a write lock.
    bool batchEntryValid(unsigned long long requested) const {
        return transactionRevision == requested ||
            (transactionRevision == requested + 1 && lastBoundaryStarted);
    }

    // A boundary is allowed on return only to close that same start.
    bool batchReturnValid(unsigned long long requested, unsigned long long entered) const {
        return transactionRevision == entered ||
            (entered == requested + 1 && transactionRevision == entered + 1 && !lastBoundaryStarted);
    }

    void clearBatchDelete() {
        ++batchGeneration;
        checkingBatch.reset();
        writingBatch.reset();
        if (!batchDelete) return;
        batchDelete.reset();
        if (popup) KillTimer(popup, BatchDeleteTimer);
        if (status == BatchDeleteHint || status == BatchConfirmHint || status == BatchUndoHint)
            status.clear();
    }

    bool batchCanConfirm(ITfContext* context) const {
        return batchDelete && batchDelete->confirmSeparately && batchDelete->prompt &&
            batchDelete->owner.get() == context && status == BatchConfirmHint && batchShortcut() &&
            batchVisible() && popup && IsWindowVisible(popup) && GetTickCount64() < batchDelete->expires;
    }

    // GetSelection can re-enter the editor even on the final scope check.
    // Keep the single range for the property query, but refresh the field
    // status and (when editing) the write lock after obtaining it. Release
    // the range before the caller makes its last local ownership check.
    template<class Refresh>
    static bool batchScopeChecked(ITfContext* context, TfEditCookie cookie, Refresh refresh,
                                  ITfRange* span) {
        auto selected = wangshu::voice_position::singleSelection(context, cookie);
        if (!selected || !refresh() ||
            inputScopeAllows(context, cookie, selected.get(), true, nullptr, true) != S_OK) return false;
        // An ordinary caret does not authorize a prefix or suffix crossing
        // another input scope. Check the actual remaining range on every read.
        return !span || (refresh() &&
            inputScopeAllows(context, cookie, span, true, nullptr, true) == S_OK);
    }

    std::shared_ptr<BatchDelete> prepareBatchDelete(ITfContext* context) {
        const auto stamp = revision, epoch = focusEpoch, generation = batchGeneration;
        // Text or selection can leave and return to the captured position before release.
        const auto observedEdit = hostEditRevision, notifications = backspaceEditRevision;
        const auto statusRevision = batchStatusRevision;
        const auto requested = transactionRevision;
        auto previewTransaction = requested;
        auto owned = [&]{
            return statusRevision == batchStatusRevision &&
                previewTransaction == transactionRevision &&
                !editNotificationDepth && observedEdit == hostEditRevision &&
                notifications == backspaceEditRevision && generation == batchGeneration &&
                batchVisible() && ownsBackspace(stamp, epoch);
        };
        auto current = [&]{
            return owned() && batchCurrent(context, stamp, epoch) && owned();
        };
        if (!current()) return {};
        using wangshu::voice_position::Snapshot;
        Snapshot before;
        bool captured = false;
        const auto result = runSynchronousEdit(context, TF_ES_READ, [&](TfEditCookie cookie) -> HRESULT {
            if (!batchEntryValid(requested)) return E_ABORT;
            previewTransaction = transactionRevision;
            VoiceGuard guard(context, true);
            // A status or focus query can change the input scope. Only local
            // ownership checks may follow the last scope check before GetText.
            auto allowed = [&](ITfRange* span = nullptr) {
                return current() && guard.DoEditSession(cookie) == S_OK &&
                    current() && batchScopeChecked(context, cookie, current, span) && owned();
            };
            if (!allowed() ||
                FAILED(wangshu::voice_position::captureChecked(context, cookie, before, false, allowed)) ||
                !before.caret || !wangshu::clipboard_edit::boundary(before) || !allowed()) return E_ABORT;
            captured = true;
            return S_OK;
        }, true);
        if (!batchReturnValid(requested, previewTransaction)) return {};
        previewTransaction = transactionRevision;
        // A successful request and session result do not prove execution.
        if (result != S_OK || !captured || !current()) return {};
        context->AddRef();
        auto owner = std::shared_ptr<ITfContext>(context, [](ITfContext* value){ value->Release(); });
        auto prepared = std::make_shared<BatchDelete>(BatchDelete{
            std::move(owner), std::move(before), std::nullopt, stamp, epoch, GetTickCount64() + 10000, observedEdit, notifications, statusRevision, previewTransaction});
        makeWindow();
        if (!current() || !popup || !SetTimer(popup, BatchDeleteTimer, 250, nullptr)) return {};
        return prepared;
    }

    // Rebuilding Ctrl+Shift is part of a fresh undo chord. Keep the original
    // proof without refreshing its lifetime or querying the editor here.
    bool keepBatchUndoOnModifier(ITfContext* context, WPARAM key) const {
        const auto& op = batchDelete;
        return voiceModifier(key) && op && op->undo && op->owner.get() == context &&
            batchSnapshotCurrent(*op) &&
            op->observedEdit == hostEditRevision && op->notifications == backspaceEditRevision &&
            !editNotificationDepth && batchVisible() && ownsBackspace(op->stamp, op->epoch) &&
            GetTickCount64() < op->expires;
    }

    void releaseBatchModifier() {
        // Consume any late Z dispatch, but do not apply it after the chord broke.
        // A fresh press after Z-up can still use the original undo.
        if (batchUndoClaim) {
            if (auto op = batchUndoClaim->operation.lock()) op->waitForZUp = true;
            batchUndoClaim->operation.reset();
        }
        if ((batchDelete && !batchDelete->undo) || !checkingBatch.expired()) {
            clearBatchDelete();
            update();
        }
    }

    void releaseBatchUndoKey(ITfContext* context) {
        batchUndoClaim.reset();
        batchUndoDown = false;
        if (batchDelete && batchDelete->owner.get() == context) batchDelete->waitForZUp = false;
    }

    // After a broken chord the host may query and dispatch the same Z
    // again without the repeat bit. Keep the barrier local to that undo.
    bool batchUndoReplay(ITfContext* context) const {
        return batchDelete && batchDelete->waitForZUp && batchDelete->owner.get() == context &&
            batchShortcut();
    }

    bool claimBatchKey(ITfContext* context, WPARAM key, LPARAM message) noexcept {
        try {
            const bool repeat = (message & PreviousKeyDown) != 0;
            if (key == VK_BACK) {
                if (batchBackClaim && *batchBackClaim == message) return true;
                batchBackClaim.reset();
                if (repeat && batchBackDown) {
                    batchBackClaim = message;
                    return true;
                }
                if (!repeat) batchBackDown = false;
                if (!repeat && batchShortcut()) {
                    // A new press supersedes an in-flight confirmation, even
                    // after the visible preview has been taken off the panel.
                    if (batchDelete || !checkingBatch.expired()) {
                        clearBatchDelete();
                        update();
                    }
                    if (auto prepared = prepareBatchDelete(context)) {
                        batchDelete = std::move(prepared);
                        batchBackClaim = message;
                        return true;
                    }
                }
            }
            if (key == VK_RETURN) {
                if (batchConfirmClaim) {
                    const auto operation = batchConfirmClaim->operation.lock();
                    // A host can omit dispatch entirely after a key-up inquiry.
                    // Do not intercept a new unrelated Enter after cancellation.
                    if (!batchDelete && !operation && !repeat) {
                        batchConfirmClaim.reset();
                        return false;
                    }
                    if (batchConfirmClaim->message != message || !operation ||
                        operation != batchDelete || !batchCanConfirm(context))
                        batchConfirmClaim->operation.reset();
                    return true;
                }
                if (batchCanConfirm(context)) {
                    batchConfirmClaim = BatchKeyClaim{message, batchDelete};
                    return true;
                }
            }
            if (key == 'Z') {
                // Repeated inquiries cannot transfer a press to a replacement undo.
                // Expiring the weak link keeps the key consumed without retaining text.
                if (batchUndoClaim) {
                    const auto operation = batchUndoClaim->operation.lock();
                    if (batchUndoClaim->message != message || !operation ||
                        operation != batchDelete || operation->owner.get() != context)
                        batchUndoClaim->operation.reset();
                    return true;
                }
                if (batchUndoReplay(context)) return true;
                if (!repeat) batchUndoDown = false;
                if (batchShortcut() &&
                    ((repeat && batchUndoDown) || (!repeat && batchDelete && batchDelete->undo &&
                    batchDelete->owner.get() == context && GetTickCount64() < batchDelete->expires))) {
                    batchUndoClaim = BatchKeyClaim{message, batchDelete};
                    return true;
                }
            }
            if (key == VK_ESCAPE) {
                if (batchEscapeClaim && !batchEscapeClaim->released &&
                    batchEscapeClaim->message == message) return true;
                batchEscapeClaim.reset();
                const auto operation = batchDelete ? batchDelete : checkingBatch.lock();
                // A release or undo can be inside its final synchronous check,
                // with no visible preview left for Escape to identify.
                if (operation && operation->owner.get() == context &&
                    (!batchDelete || (!operation->undo && (batchBackDown || operation->confirmSeparately)))) {
                    batchEscapeClaim = BatchKeyClaim{message, operation};
                    // The host may omit dispatch or deliver it after Backspace
                    // is released. Retire only the operation claimed here.
                    clearBatchDelete();
                    update();
                    return true;
                }
            }
            if (batchDelete && !voiceModifier(key)) {
                clearBatchDelete();
                update();
            }
        } catch (...) {
            clearBatchDelete();
        }
        return false;
    }

    bool dispatchBatchKey(ITfContext* context, WPARAM key, LPARAM message) noexcept {
        if (key == VK_BACK && batchBackClaim && *batchBackClaim == message) {
            batchBackClaim.reset();
            if (message & PreviousKeyDown) return true;
            batchBackDown = true;
            // Track dispatches only. Repeated inquiries and auto-repeat are
            // not additional physical presses. Saturate instead of wrapping.
            if (pendingBatchReleases != ~0u) ++pendingBatchReleases;
            auto operation = batchDelete;
            try {
                if (operation && !operation->undo && operation->owner.get() == context && batchShortcut() &&
                    batchCurrent(context, operation->stamp, operation->epoch) && batchDelete == operation &&
                    batchSnapshotCurrent(*operation) &&
                    operation->observedEdit == hostEditRevision && operation->notifications == backspaceEditRevision &&
                    GetTickCount64() < operation->expires) {
                    clearUppercase();
                    clearVoiceUndo();
                    clearCalculation();
                    if (batchDelete == operation && !operation->releasedBeforePrompt &&
                        batchSnapshotCurrent(*operation) &&
                        popup && GetTickCount64() < operation->expires) {
                        operation->confirmSeparately = pendingBatchReleases > 1;
                        const auto hint = operation->confirmSeparately ? BatchConfirmHint : BatchDeleteHint;
                        status = hint;
                        update();
                        if (popup) UpdateWindow(popup);
                        // Arm the release only after the preview has been shown.
                        if (batchDelete == operation && !operation->releasedBeforePrompt &&
                            batchSnapshotCurrent(*operation) &&
                            popup && IsWindowVisible(popup) && status == hint &&
                            GetTickCount64() < operation->expires) {
                            operation->prompt = true;
                            return true;
                        }
                    }
                }
            } catch (...) {}
            if (batchDelete == operation) {
                clearBatchDelete();
                update();
            }
            return true;
        }
        if (key == VK_RETURN && batchConfirmClaim) {
            const auto claim = std::exchange(batchConfirmClaim, std::nullopt);
            const auto operation = claim->operation.lock();
            if (claim->message == message && !(message & PreviousKeyDown) &&
                operation && operation == batchDelete && batchCanConfirm(context))
                applyBatchDelete(context, false);
            return true;
        }
        if (key == 'Z' && batchUndoClaim) {
            const auto claim = std::exchange(batchUndoClaim, std::nullopt);
            batchUndoDown = true;
            const auto operation = claim->operation.lock();
            if (claim->message == message && !(message & PreviousKeyDown) && batchShortcut() &&
                operation && operation == batchDelete && operation->owner.get() == context)
                applyBatchDelete(context, true);
            return true;
        }
        if (key == 'Z' && batchUndoReplay(context)) return true;
        if (key == VK_ESCAPE && batchEscapeClaim) {
            const auto claim = std::exchange(batchEscapeClaim, std::nullopt);
            const auto operation = claim->operation.lock();
            if (claim->message == message && operation && operation->owner.get() == context &&
                (operation == batchDelete || operation == checkingBatch.lock())) {
                clearBatchDelete();
                update();
            }
            return true;
        }
        if (batchDelete && !voiceModifier(key)) {
            clearBatchDelete();
            update();
        }
        return false;
    }

    // Batch edits and speech undo have an exact, bounded snapshot. A final moving
    // read would call ShiftStart on the host *after* the last characters
    // were returned. Compare a non-moving read instead, including a spare
    // unit for growth. Keep the checked chunked path for short providers.
    template<class Allowed>
    static bool expectedDocumentMatches(ITfContext* context, TfEditCookie cookie,
                                     const std::wstring& expected, Allowed allowed) {
        using namespace wangshu::voice_position;
        if (expected.size() > MaxUnits) return false;
        ITfRange* raw = nullptr;
        const HRESULT start = context->GetStart(cookie, &raw);
        Range full(raw);
        if (start != S_OK || !full) return false;
        raw = nullptr;
        const HRESULT finish = context->GetEnd(cookie, &raw);
        Range end(raw);
        if (finish != S_OK || !end ||
            full->ShiftEndToRange(cookie, end.get(), TF_ANCHOR_END) != S_OK) return false;

        std::wstring observed(expected.size() + 1, L'\0');
        size_t offset = 0;
        for (unsigned call = 0; call < 64; ++call) {
            const auto limit = static_cast<ULONG>(observed.size() - offset);
            ULONG count = 0;
            if (!rangeAllowed(allowed, full.get()) ||
                full->GetText(cookie, 0, observed.data() + offset, limit, &count) != S_OK ||
                count >= limit || expected.compare(offset, count, observed, offset, count) != 0)
                return false;
            if (offset + count == expected.size()) return true;
            if (!count) return false;
            // A provider may cap each transfer. Restart once at the origin
            // to confirm the initial partial prefix too. Never move the range
            // after the last successful comparison.
            if (call == 0) continue;
            Range previous;
            if (clone(full.get(), previous) != S_OK || !previous) return false;
            const LONG step = static_cast<LONG>(count);
            LONG shifted = 0, progress = 0, remaining = 0;
            if (full->ShiftStart(cookie, step, &shifted, nullptr) != S_OK || shifted != step ||
                full->CompareStart(cookie, previous.get(), TF_ANCHOR_START, &progress) != S_OK ||
                progress <= 0 ||
                full->CompareStart(cookie, end.get(), TF_ANCHOR_END, &remaining) != S_OK ||
                remaining >= 0) return false;
            offset += count;
        }
        return false;
    }

    template<class Allowed>
    static bool expectedBatchSnapshot(ITfContext* context, TfEditCookie cookie, ITfRange* caret,
                                      const wangshu::voice_position::Snapshot& expected, Allowed allowed) {
        using namespace wangshu::voice_position;
        if (expected.caret > expected.text.size() || !textValid(expected.text) ||
            !wangshu::grapheme_backspace::stillAtOffsets(
                context, cookie, caret, expected.caret, expected.caret) ||
            !expectedDocumentMatches(context, cookie, expected.text, allowed)) return false;

        // Keep a separate moving read from the current document origin to
        // the live caret. A full-text match alone cannot establish its offset.
        ITfRange* raw = nullptr;
        const HRESULT start = context->GetStart(cookie, &raw);
        Range prefix(raw);
        std::wstring text;
        return start == S_OK && prefix &&
            prefix->ShiftEndToRange(cookie, caret, TF_ANCHOR_START) == S_OK &&
            readChecked(cookie, prefix.get(), text, false, allowed) == S_OK &&
            text.size() == expected.caret && expected.text.compare(0, expected.caret, text) == 0 &&
            wangshu::grapheme_backspace::sameCaret(context, cookie, caret);
    }

    void applyBatchDelete(ITfContext* context, bool undo) noexcept {
        auto operation = batchDelete;
        clearBatchDelete();
        const auto generation = batchGeneration, observedEdit = hostEditRevision;
        const auto notifications = backspaceEditRevision;
        try {
            if (!operation || operation->owner.get() != context || undo != operation->undo.has_value() ||
                GetTickCount64() >= operation->expires) { update(); return; }
            // Failed lock or update queries can leave hostEditRevision unchanged.
            // Keep the original notification boundary through key-up and undo.
            if (!batchSnapshotCurrent(*operation) ||
                operation->observedEdit != observedEdit || operation->notifications != notifications) {
                status = L"正文或光标已变化，操作已取消";
                update();
                return;
            }
            // Keep cancellation live through the last host query. This weak
            // link cannot retain a snapshot after the synchronous call ends.
            checkingBatch = operation;
            if (!batchCurrent(context, operation->stamp, operation->epoch)) {
                if (generation == batchGeneration) update();
                return;
            }
            auto unexpired = [&]{ return observedEdit == hostEditRevision && generation == batchGeneration && GetTickCount64() < operation->expires; };
            auto current = [&]{ return batchCurrent(context, operation->stamp, operation->epoch) && unexpired(); };
            // Keep the original transaction across all preflight calls.
            // Only the request itself may carry its surrounding boundaries.
            const auto requested = operation->transaction;
            auto batchTransaction = requested;
            auto owned = [&]{
                return operation->statusRevision == batchStatusRevision &&
                    batchTransaction == transactionRevision &&
                    !editNotificationDepth && notifications == backspaceEditRevision &&
                    batchVisible() && ownsBackspace(operation->stamp, operation->epoch) && unexpired();
            };
            // InWriteSession can re-enter the service. Check only local ownership after it.
            auto ownsWrite = [&]{
                return owned() && holdsWriteLock(context) && owned();
            };
            using wangshu::clipboard_edit::Edit;
            using wangshu::voice_position::Snapshot;
            const auto& expected = operation->expected;
            const Edit edit = undo ? std::move(*operation->undo) :
                Edit{0, expected.caret, L"", {expected.text.substr(expected.caret), 0}};
            std::optional<Edit> reverse;
            if (!undo) reverse = wangshu::clipboard_edit::insert(edit.after, expected.text.substr(0, expected.caret));
            if (!undo && !reverse) { update(); return; }
            bool attempted = false, verified = false;
            if (!owned()) { update(); return; }
            const auto result = runSynchronousEdit(context, TF_ES_READWRITE, [&](TfEditCookie cookie) -> HRESULT {
                if (!batchEntryValid(requested)) return E_ABORT;
                batchTransaction = transactionRevision;
                VoiceGuard guard(context, true);
                auto writable = [&]{ return current() && ownsWrite(); };
                auto allowed = [&](ITfRange* span = nullptr) {
                    return ownsWrite() && current() && guard.DoEditSession(cookie) == S_OK &&
                        writable() && batchScopeChecked(context, cookie, writable, span) && owned();
                };
                if (!allowed()) return E_ABORT;
                auto caret = wangshu::grapheme_backspace::collapsedCaret(context, cookie);
                if (!caret) return E_ABORT;
                // Comparing the caret may re-enter the editor. Check the
                // scope and lock after it, immediately before each text read.
                auto anchored = [&](ITfRange* span = nullptr) {
                    return ownsWrite() &&
                        wangshu::grapheme_backspace::sameCaret(context, cookie, caret.get()) &&
                        allowed(span);
                };
                // The preview already fixes the exact text and offset. Sample
                // the full range independently on each side of constructing
                // the edit, so a cached first transfer cannot authorize it.
                const auto& before = expected;
                if (!expectedBatchSnapshot(context, cookie, caret.get(), before, anchored) ||
                    !anchored()) return E_ABORT;
                // Both operations start at the document origin. Undo inserts
                // at the collapsed caret left by the prefix deletion.
                if (edit.begin != 0 || edit.end != before.caret) return E_ABORT;
                auto range = wangshu::clipboard_edit::editRangeChecked(caret.get(), cookie, before, edit, anchored);
                auto target = wangshu::grapheme_backspace::plannedRange(context, cookie, edit.begin, edit.end);
                if (!range || !target ||
                    !wangshu::grapheme_backspace::stillAtOffsets(context, cookie, target.get(), edit.begin, edit.end) ||
                    !wangshu::grapheme_backspace::sameBounds(cookie, range.get(), target.get()) || !owned())
                    return E_ABORT;

                // Both live ranges can move together. Verify the actual prefix
                // again after CompareEnd, then include the text after the caret.
                std::wstring prefix;
                if (!anchored() ||
                    FAILED(wangshu::voice_position::readChecked(cookie, range.get(), prefix, false, anchored)) ||
                    prefix.size() != before.caret || before.text.compare(0, before.caret, prefix) != 0 ||
                    !expectedDocumentMatches(context, cookie, before.text, anchored) ||
                    !allowed(range.get())) return E_ABORT;

                // A same-length host edit can move all earlier live ranges
                // and the caret together. Rebuild both absolute offsets only
                // after the last lock, status and input-scope callbacks.
                auto absolute = wangshu::grapheme_backspace::plannedRange(
                    context, cookie, 0, before.caret);
                if (!absolute || !owned() ||
                    !wangshu::grapheme_backspace::sameDocumentExtent(context, cookie, before.text.size()) ||
                    !owned()) return E_ABORT;

                // Reconcile a fresh, single insertion point with the exact
                // range passed to SetText without reading any more characters.
                auto selection = wangshu::grapheme_backspace::collapsedCaret(context, cookie);
                if (!selection || !owned()) return E_ABORT;
                auto startsAt = [&](ITfRange* point, ITfRange* reference, TfAnchor anchor) {
                    LONG relation = 1;
                    return point->CompareStart(cookie, reference, anchor, &relation) == S_OK &&
                           relation == 0 && owned();
                };
                if (!startsAt(range.get(), absolute.get(), TF_ANCHOR_START) ||
                    !startsAt(selection.get(), absolute.get(), TF_ANCHOR_END) ||
                    !startsAt(selection.get(), caret.get(), TF_ANCHOR_START) ||
                    !startsAt(selection.get(), range.get(), TF_ANCHOR_END)) return E_ABORT;
                if (!owned() || checkingBatch.lock() != operation) return E_ABORT;
                if (operation->confirmSeparately && (!popup || !IsWindowVisible(popup))) return E_ABORT;
                // The host can pump the key queue while it supplies a range.
                // Check the modifier snapshot again for release, confirmation
                // and undo even if the corresponding key-up was not forwarded.
                if (!batchShortcut() || !owned()) return E_ABORT;
                // After this transition, Escape must not interrupt placement
                // of text that the host has already changed.
                writingBatch = std::move(checkingBatch);
                attempted = true;
                if (range->SetText(cookie, 0, edit.replacement.c_str(), static_cast<LONG>(edit.replacement.size())) != S_OK ||
                    !owned() || !wangshu::clipboard_edit::finishPlacement(context, cookie, caret.get(), edit.after, allowed, owned))
                    return E_FAIL;
                Snapshot after;
                if (FAILED(wangshu::voice_position::captureChecked(context, cookie, after, false, allowed)) ||
                    !(after == edit.after) || !allowed() || !ownsWrite()) return E_FAIL;
                operation->awaitingWriteEnd = !undo;
                verified = true;
                return S_OK;
            }, true);
            const bool returned = batchReturnValid(requested, batchTransaction);
            const auto publication = transactionRevision;
            // Status and focus checks below can dispatch another edit by
            // the same client. It cannot belong to the finished request.
            operation->awaitingWriteEnd = false;
            if (!batchCurrent(context, operation->stamp, operation->epoch) || generation != batchGeneration) return;
            invalidatePending();
            // The host can skip the session or mask a failed edit. Only our
            // own successful write, placement and readback may publish undo.
            const bool confirmed = returned && publication == transactionRevision &&
                verified && result == S_OK &&
                operation->statusRevision == batchStatusRevision && observedEdit == hostEditRevision &&
                (undo || operation->notifications == backspaceEditRevision);
            if (confirmed && !undo && popup && SetTimer(popup, BatchDeleteTimer, 250, nullptr)) {
                batchDelete = std::make_shared<BatchDelete>(BatchDelete{
                    std::move(operation->owner), edit.after, std::move(reverse),
                    revision, focusEpoch, GetTickCount64() + 20000, observedEdit, operation->notifications,
                    operation->statusRevision, publication});
                status = BatchUndoHint;
            } else if (confirmed) {
                status = undo ? L"已撤销本次批量删除" : L"已批量删除";
            } else {
                status = attempted ? L"编辑器未确认操作结果，请核对正文" : L"正文或光标已变化，操作已取消";
            }
            update();
        } catch (...) {
            update();
        }
    }
