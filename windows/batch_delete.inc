    static bool batchShortcut() {
        return ctrl() && shift() && !(GetKeyState(VK_MENU) & 0x8000);
    }

    bool batchVisible() const {
        return !clipboardPanel && hostShowsOwnUI && !(activationFlags & TF_TMAE_UIELEMENTENABLEDONLY);
    }

    bool batchCurrent(ITfContext* context, unsigned long long stamp, unsigned long long epoch) {
        return !editNotificationDepth && batchVisible() && backspaceCurrent(context, stamp, epoch, StatusCheck::RequireSuccess) && batchVisible();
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

    std::shared_ptr<BatchDelete> prepareBatchDelete(ITfContext* context) {
        const auto stamp = revision, epoch = focusEpoch, generation = batchGeneration;
        // Text or selection can leave and return to the captured position before release.
        const auto observedEdit = hostEditRevision, notifications = backspaceEditRevision;
        auto owned = [&]{
            return !editNotificationDepth && observedEdit == hostEditRevision &&
                notifications == backspaceEditRevision && generation == batchGeneration &&
                batchVisible() && ownsBackspace(stamp, epoch);
        };
        auto current = [&]{
            return owned() && batchCurrent(context, stamp, epoch) && owned();
        };
        if (!current()) return {};
        using wangshu::voice_position::Snapshot;
        Snapshot before;
        const auto result = runSynchronousEdit(context, TF_ES_READ, [&](TfEditCookie cookie) -> HRESULT {
            VoiceGuard guard(context, true);
            // A status or focus query can change the input scope. Only local
            // ownership checks may follow the last scope check before GetText.
            auto allowed = [&]{
                return current() && guard.DoEditSession(cookie) == S_OK &&
                    current() && guard.DoEditSession(cookie) == S_OK && owned();
            };
            if (!allowed() ||
                FAILED(wangshu::voice_position::captureChecked(context, cookie, before, false, allowed)) ||
                !before.caret || !wangshu::clipboard_edit::boundary(before) || !allowed()) return E_ABORT;
            return S_OK;
        });
        if (result != S_OK || !current()) return {};
        context->AddRef();
        auto owner = std::shared_ptr<ITfContext>(context, [](ITfContext* value){ value->Release(); });
        auto prepared = std::make_shared<BatchDelete>(BatchDelete{
            std::move(owner), std::move(before), std::nullopt, stamp, epoch, GetTickCount64() + 10000, observedEdit, notifications});
        makeWindow();
        if (!current() || !popup || !SetTimer(popup, BatchDeleteTimer, 250, nullptr)) return {};
        return prepared;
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
                if (!repeat) batchUndoDown = false;
                if (batchShortcut() &&
                    ((repeat && batchUndoDown) || (!repeat && batchDelete && batchDelete->undo &&
                    batchDelete->owner.get() == context && GetTickCount64() < batchDelete->expires))) {
                    batchUndoClaim = BatchKeyClaim{message, batchDelete};
                    return true;
                }
            }
            if (key == VK_ESCAPE) {
                if (batchEscapeClaim && batchEscapeClaim->message == message) return true;
                batchEscapeClaim.reset();
                const auto operation = batchDelete ? batchDelete : checkingBatch.lock();
                if (operation && !operation->undo && (batchBackDown || operation->confirmSeparately)) {
                    batchEscapeClaim = BatchKeyClaim{message, operation};
                    // Dispatch can be deferred until the host query returns.
                    if (!batchDelete) {
                        clearBatchDelete();
                        update();
                    }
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
                    operation->observedEdit == hostEditRevision && operation->notifications == backspaceEditRevision &&
                    GetTickCount64() < operation->expires) {
                    clearUppercase();
                    clearVoiceUndo();
                    clearCalculation();
                    if (batchDelete == operation && !operation->releasedBeforePrompt &&
                        popup && GetTickCount64() < operation->expires) {
                        operation->confirmSeparately = pendingBatchReleases > 1;
                        const auto hint = operation->confirmSeparately ? BatchConfirmHint : BatchDeleteHint;
                        status = hint;
                        update();
                        if (popup) UpdateWindow(popup);
                        // Arm the release only after the preview has been shown.
                        if (batchDelete == operation && !operation->releasedBeforePrompt &&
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
            if (operation->observedEdit != observedEdit || operation->notifications != notifications) {
                status = L"正文或光标已变化，操作已取消";
                update();
                return;
            }
            // Keep cancellation live through the last host query. This weak
            // link cannot retain a snapshot after the synchronous call ends.
            if (operation->confirmSeparately) checkingBatch = operation;
            if (!batchCurrent(context, operation->stamp, operation->epoch)) {
                if (generation == batchGeneration) update();
                return;
            }
            auto unexpired = [&]{ return observedEdit == hostEditRevision && generation == batchGeneration && GetTickCount64() < operation->expires; };
            auto current = [&]{ return batchCurrent(context, operation->stamp, operation->epoch) && unexpired(); };
            auto owned = [&]{
                return !editNotificationDepth && notifications == backspaceEditRevision &&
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
            bool attempted = false;
            const auto result = runSynchronousEdit(context, TF_ES_READWRITE, [&](TfEditCookie cookie) -> HRESULT {
                VoiceGuard guard(context, true);
                auto allowed = [&]{
                    return ownsWrite() && current() && guard.DoEditSession(cookie) == S_OK &&
                        current() && ownsWrite() && guard.DoEditSession(cookie) == S_OK && owned();
                };
                if (!allowed()) return E_ABORT;
                auto caret = wangshu::grapheme_backspace::collapsedCaret(context, cookie);
                if (!caret) return E_ABORT;
                auto anchored = [&]{
                    return allowed() && wangshu::grapheme_backspace::sameCaret(context, cookie, caret.get()) && owned();
                };
                Snapshot before;
                if (FAILED(wangshu::voice_position::captureChecked(context, cookie, before, false, anchored)) ||
                    !(before == expected) || !anchored()) return E_ABORT;
                auto range = wangshu::clipboard_edit::editRangeChecked(caret.get(), cookie, before, edit, anchored);
                auto target = wangshu::grapheme_backspace::plannedRange(context, cookie, edit.begin, edit.end);
                if (!range || !target ||
                    !wangshu::grapheme_backspace::confirmTarget(context, cookie, caret.get(), before, anchored) ||
                    !wangshu::grapheme_backspace::sameDocumentExtent(context, cookie, before.text.size()) ||
                    !wangshu::grapheme_backspace::stillAtOffsets(context, cookie, target.get(), edit.begin, edit.end) ||
                    !wangshu::grapheme_backspace::sameCaret(context, cookie, caret.get()) ||
                    !wangshu::grapheme_backspace::sameBounds(cookie, range.get(), target.get()) || !owned())
                    return E_ABORT;
                if (operation->confirmSeparately) {
                    if (checkingBatch.lock() != operation || !popup || !IsWindowVisible(popup) ||
                        !batchShortcut()) return E_ABORT;
                    writingBatch = std::move(checkingBatch);
                }
                attempted = true;
                if (range->SetText(cookie, 0, edit.replacement.c_str(), static_cast<LONG>(edit.replacement.size())) != S_OK ||
                    !wangshu::clipboard_edit::finishPlacement(context, cookie, caret.get(), edit.after, allowed, owned))
                    return E_FAIL;
                Snapshot after;
                return SUCCEEDED(wangshu::voice_position::captureChecked(context, cookie, after, false, allowed)) &&
                    after == edit.after && allowed() && ownsWrite() ? S_OK : E_FAIL;
            });
            if (!batchCurrent(context, operation->stamp, operation->epoch) || generation != batchGeneration) return;
            invalidatePending();
            const bool confirmed = result == S_OK && observedEdit == hostEditRevision;
            if (confirmed && !undo && popup && SetTimer(popup, BatchDeleteTimer, 250, nullptr)) {
                batchDelete = std::make_shared<BatchDelete>(BatchDelete{
                    std::move(operation->owner), edit.after, std::move(reverse),
                    revision, focusEpoch, GetTickCount64() + 20000, observedEdit, backspaceEditRevision});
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
