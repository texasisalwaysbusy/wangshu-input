// Included by text_service.cpp. Clipboard state belongs to one TSF service.
namespace {
std::string clipboardLabel(std::wstring text) {
    if (text==L" ") return "〔空格〕";
    if (text==L"\n"||text==L"\r"||text==L"\r\n") return "〔换行〕";
    if (text==L"\t") return "〔制表符〕";
    for (auto& ch:text) if (ch==L'\n'||ch==L'\r'||ch==L'\t') ch=L' ';
    if (text.size()>64) {
        const auto end=text[63]>=0xd800&&text[63]<=0xdbff?63:64;
        text.resize(end);
        text+=L"…";
    }
    return narrow(text);
}

HWND clipboardForeground(ITfContext* context) {
    ITfContextView* view=nullptr;
    if (FAILED(context->GetActiveView(&view))||!view) {drop(view);return nullptr;}
    HWND window=nullptr;
    const auto result=view->GetWnd(&window);
    view->Release();
    if (FAILED(result)||!window) return nullptr;
    const auto root=GetAncestor(window,GA_ROOT);
    return root&&root==GetForegroundWindow()?root:nullptr;
}
}

bool TextService::clipboardState(ITfContext* context,std::uint64_t epoch) const {
    return !editNotificationDepth&&context&&manager&&loaded&&focusEpoch==epoch&&!composition&&buffer.empty()&&
        !privateInput&&!listening&&voiceReview.empty()&&
        !(activationFlags&(TF_TMAE_SECUREMODE|TF_TMAE_COMLESS|TF_TMAE_CONSOLE));
}

bool TextService::clipboardContext(ITfContext* context,std::uint64_t epoch) {
    if (!clipboardState(context,epoch)||disabled(context,StatusCheck::RequireSuccess)) return false;
    auto* target=focused();
    const bool same=target==context;
    drop(target);
    return same&&clipboardState(context,epoch);
}

bool TextService::clipboardCurrent(const std::shared_ptr<ClipboardPanel>& panel,std::uint64_t generation) {
    auto ownsPanel=[&] {
        return panel&&clipboardPanel==panel&&panel->generation==generation&&panel->observedEdit==hostEditRevision;
    };
    return ownsPanel()&&clipboardContext(panel->owner.get(),panel->epoch)&&ownsPanel();
}

HRESULT TextService::clipboardScope(ITfContext* context, TfEditCookie cookie, bool requireExplicit,
                                    ITfRange* span) {
    return contextScope(context, cookie, true, span, requireExplicit);
}

bool TextService::verifyClipboard(const std::shared_ptr<ClipboardPanel>& panel,std::uint64_t generation) {
    auto current=[&]{return clipboardCurrent(panel,generation);};
    if (!current()) return false;
    auto* context=panel->owner.get();
    const auto result=runSynchronousEdit(context,TF_ES_READ,[&](TfEditCookie cookie) {
        auto allowed=[&](ITfRange* span = nullptr) {
            return current()&&clipboardScope(context,cookie)==S_OK&&current()&&clipboardScope(context, cookie, false, span)==S_OK&&
                clipboardState(context,panel->epoch)&&clipboardPanel==panel&&panel->generation==generation&&
                panel->observedEdit==hostEditRevision;
        };
        if (!allowed()) return E_ABORT;
        wangshu::voice_position::Snapshot fresh;
        if (FAILED(wangshu::voice_position::captureChecked(context,cookie,fresh,false,allowed))||
            !(fresh==panel->expected)||!allowed()) return E_ABORT;
        return S_OK;
    });
    return result==S_OK&&current();
}

void TextService::startClipboard(ITfContext* context) {
    const auto epoch=focusEpoch,stamp=revision,observedEdit=hostEditRevision;
    auto owned=[&]{return clipboardState(context,epoch)&&revision==stamp&&observedEdit==hostEditRevision;};
    auto current=[&]{return owned()&&clipboardContext(context,epoch)&&owned();};
    auto report=[&](const wchar_t* message){
        if(current()){status=message;update();}
    };
    if (!current()) return;
    auto panel=std::make_shared<ClipboardPanel>();
    context->AddRef();
    panel->owner=std::shared_ptr<ITfContext>(context,[](ITfContext* value){value->Release();});
    panel->epoch=epoch;
    panel->observedEdit=observedEdit;
    if (runSynchronousEdit(context,TF_ES_READ,[&](TfEditCookie cookie) {
            auto allowed=[&](ITfRange* span = nullptr) {
                return current()&&clipboardScope(context,cookie)==S_OK&&current()&&
                    clipboardScope(context, cookie, false, span)==S_OK&&owned();
            };
            if (!allowed()||
                FAILED(wangshu::voice_position::captureChecked(context,cookie,panel->expected,false,allowed))||!allowed()||
                !wangshu::clipboard_edit::boundary(panel->expected)) return E_ABORT;
            return S_OK;
        })!=S_OK||!current()) {
        report(L"当前编辑器无法确认剪贴板插入位置");
        return;
    }
    try {
        if (!clipboardStore) clipboardStore=std::make_shared<wangshu::ClipboardStore>();
        const auto store=clipboardStore;
        panel->history=store->read(wangshu::WindowsPersonalStore::learningNow());
    } catch (...) {
        report(L"本地剪贴板历史不可用，请在个人数据管理程序中检查");
        return;
    }
    if (!current()) return;
    clipboardPanel=panel;
    publishClipboard(panel);
}

void TextService::clearClipboard() noexcept {
    clipboardPanel.reset();
    if (clipboardListening&&popup) RemoveClipboardFormatListener(popup);
    clipboardListening=false;
    clipboardSequence=0;
}

void TextService::publishClipboard(const std::shared_ptr<ClipboardPanel>& panel) {
    if (clipboardPanel!=panel) return;
    const bool replacing = panel->generation != 0 || uiCandidates != nullptr;
    const auto generation=++clipboardGeneration;
    panel->generation=generation;
    endCandidateUI(false);
    // Closing the previous candidate list may reenter this very panel.
    // Only the newest generation may display its tokens.
    if (clipboardPanel!=panel||panel->generation!=generation) return;
    // Ending a list can change focus, selection or input scope. The host
    // may also reenter verification, so retire only this exact generation.
    if (replacing) {
        const bool valid = verifyClipboard(panel,generation);
        if (clipboardPanel != panel || panel->generation != generation) return;
        const auto store = clipboardStore;
        const auto now = wangshu::WindowsPersonalStore::learningNow();
        if (!valid || !store || !(panel->splitEntry
                ? store->currentForEdit(*panel->splitEntry,now)
                : store->currentForDisplay(panel->history,now))) {
            // The editor may already have accepted an insertion or reversal.
            // Retire the menu without replaying or compensating that edit.
            clearClipboard();
            status = L"编辑位置或剪贴板已变化，请核对正文后重新打开";
            update();
            return;
        }
    }
    if (panel->splitEntry) status=L"选中即插入 · 再选撤回此块 · PgUp/PgDn 翻页 · 退格返回";
    else if (panel->history.items.empty())
        status=panel->history.recording?L"暂无历史 · 可在此编辑器复制纯文本":L"暂无历史 · 在个人数据管理程序中开启";
    else status=L"1–9 选择操作 · PgUp/PgDn 翻页 · Esc 关闭";
    update();
}

void TextService::clipboardCandidates() {
    const auto panel=clipboardPanel;
    displayed=CandidateProof{};
    displayed.clipboardGeneration=panel->generation;
    displayed.context=panel->owner.get();
    candidates.clear();
    if (panel->splitEntry) {
        const auto start=panel->page*wangshu::clipboard_edit::SplitPage;
        const auto end=std::min(start+wangshu::clipboard_edit::SplitPage,panel->split.tokens.size());
        for (size_t index=start;index<end;++index) {
            const bool selected=panel->split.selected(index);
            auto label=clipboardLabel(panel->split.tokens[index]);
            if (selected) label="✓ "+label;
            candidates.push_back({std::move(label),selected?"撤回此块":"插入此块"});
        }
    } else {
        const auto start=panel->page*wangshu::clipboard_edit::HistoryPage;
        const auto end=std::min(start+wangshu::clipboard_edit::HistoryPage,panel->history.items.size());
        for (size_t index=start;index<end;++index) {
            auto label=clipboardLabel(wide(panel->history.items[index].text));
            candidates.push_back({"插入 · "+label,"剪贴板"});
            candidates.push_back({"拆词 · "+label,"剪贴板"});
        }
    }
    auto* context=panel->owner.get();
    context->AddRef();
    drop(candidateContext);
    candidateContext=context;
}

bool TextService::applyClipboard(const std::shared_ptr<ClipboardPanel>& panel,std::uint64_t generation,
                                const wangshu::ClipboardItem& item,const wangshu::clipboard_edit::Edit& edit,bool& attempted,
                                std::uint64_t gesture) {
    const auto store=clipboardStore;
    auto current=[&]{return clipboardCurrent(panel,generation);};
    if (!store||!current()) return false;
    const auto stamp=revision,notifications=backspaceEditRevision;
    // This check must not call the host after the final text/range verification.
    auto owned=[&] {
        return clipboardState(panel->owner.get(),panel->epoch)&&notifications==backspaceEditRevision&&
            panel->observedEdit==hostEditRevision&&store==clipboardStore&&clipboardPanel==panel&&
            panel->generation==generation&&revision==stamp&&(attempted||currentGesture(gesture));
    };
    auto* context=panel->owner.get();
    const auto result=runSynchronousEdit(context,TF_ES_READWRITE,[&](TfEditCookie cookie) {
        // Host status, lock and scope queries can re-enter one another. A
        // private transition must not be followed by another text read.
        auto authorized=[&](ITfRange* span = nullptr) {
            return owned()&&current()&&holdsWriteLock(context)&&owned()&&clipboardScope(context, cookie, false, span)==S_OK&&owned();
        };
        auto allowed = [&](ITfRange* span = nullptr) { return authorized() && authorized(span); };
        if (!allowed()) return E_ABORT;
        const auto caret=wangshu::grapheme_backspace::collapsedCaret(context,cookie);
        wangshu::voice_position::Snapshot before;
        if (!caret||FAILED(wangshu::voice_position::captureChecked(context,cookie,before,false,allowed))||
            !(before==panel->expected)||!allowed()) return E_ABORT;
        const auto range=wangshu::clipboard_edit::editRangeChecked(caret.get(),cookie,before,edit,allowed);
        if (!range||!allowed()||!wangshu::grapheme_backspace::sameCaret(context,cookie,caret.get())||!owned()) return E_ABORT;
        // A prefix read or scope callback may replace the suffix without moving
        // the caret. Check the edit range first, then the prefix and full body.
        const auto checked=wangshu::clipboard_edit::editRangeChecked(caret.get(),cookie,before,edit,allowed);
        if (!checked||!wangshu::grapheme_backspace::sameBounds(cookie,range.get(),checked.get())||
            !wangshu::grapheme_backspace::confirmTarget(context,cookie,caret.get(),before,allowed)||!owned()) return E_ABORT;
        // Two live ranges cloned from the same caret may drift together. Rebuild
        // the intended offsets from the document start before mutating anything.
        const auto target=wangshu::grapheme_backspace::plannedRange(context,cookie,edit.begin,edit.end);
        if (!target||!allowed(range.get())||!wangshu::grapheme_backspace::confirmTarget(context,cookie,caret.get(),before,allowed)||
            !wangshu::grapheme_backspace::sameBounds(cookie,range.get(),target.get())||!owned()) return E_ABORT;
        // Re-entry may have removed or replaced the chosen item. Pinning or
        // reordering an unchanged item is harmless.
        if (!store->currentForEdit(item,wangshu::WindowsPersonalStore::learningNow())||!owned()) return E_ABORT;
        attempted=true;
        if (FAILED(range->SetText(cookie,0,edit.replacement.c_str(),static_cast<LONG>(edit.replacement.size())))||
            !allowed()) return E_ABORT;
        if (!wangshu::clipboard_edit::finishPlacement(context,cookie,caret.get(),edit.after,allowed,owned))
            return E_ABORT;
        wangshu::voice_position::Snapshot after;
        if (FAILED(wangshu::voice_position::captureChecked(context,cookie,after,false,allowed))||
            !(after==edit.after)||!allowed()) return E_ABORT;
        return S_OK;
    });
    return result==S_OK&&current();
}

bool TextService::selectClipboard(const CandidateProof& expected,size_t index) {
    auto panel=clipboardPanel;
    const auto generation=expected.clipboardGeneration;
    if (!panel||index>=candidates.size()||expected.context!=panel->owner.get()||
        !clipboardCurrent(panel,generation)||!currentGesture(expected.popupGesture)) return false;
    auto close=[&](const wchar_t* message) {
        if (clipboardPanel==panel&&panel->generation==generation) {
            clearClipboard();
            status=message;
            update();
        }
    };
    try {
        if (!verifyClipboard(panel,generation)) {
            close(L"编辑位置已变化，请重新打开剪贴板");
            return false;
        }
        if (!currentGesture(expected.popupGesture)) return false;
        const auto itemIndex=panel->page*wangshu::clipboard_edit::HistoryPage+index/2;
        if (!panel->splitEntry&&itemIndex>=panel->history.items.size()) return false;
        const auto item=panel->splitEntry?*panel->splitEntry:panel->history.items[itemIndex];
        if (!panel->splitEntry&&index%2) {
            const auto store=clipboardStore;
            if (!store||!clipboardCurrent(panel,generation)||store!=clipboardStore||
                !store->currentForEdit(item,wangshu::WindowsPersonalStore::learningNow())) {
                close(L"剪贴板条目已变化，请重新打开");
                return false;
            }
            auto text=wide(item.text);
            auto tokens=wangshu::clipboard_edit::split(text);
            if (tokens.empty()||!wangshu::voice_position::textValid(text)) return false;
            if (!currentGesture(expected.popupGesture)) return false;
            panel->splitEntry=item;
            panel->split={std::move(tokens),{},panel->expected.caret};
            panel->page=0;
            publishClipboard(panel);
            return true;
        }
        auto next=panel->split;
        auto edit=panel->splitEntry
            ?next.toggle(panel->page*wangshu::clipboard_edit::SplitPage+index,panel->expected)
            :wangshu::clipboard_edit::insert(panel->expected,wide(item.text));
        bool attempted=false;
        if (!edit||!applyClipboard(panel,generation,item,*edit,attempted,expected.popupGesture)) {
            if (!attempted&&!currentGesture(expected.popupGesture)) return false;
            close(attempted?L"剪贴板写入结果未确认，请核对正文":L"编辑器无法确认剪贴板操作");
            return false;
        }
        if (!panel->splitEntry) {
            close(L"");
            return true;
        }
        panel->expected=std::move(edit->after);
        panel->split=std::move(next);
        publishClipboard(panel);
        return true;
    } catch (...) {
        close(L"剪贴板操作已停止，请核对正文");
        return false;
    }
}

void TextService::syncClipboardListener() noexcept {
    const bool wanted=popup&&clipboardPanel&&!clipboardPanel->splitEntry&&clipboardPanel->history.recording&&
                      hostShowsOwnUI&&IsWindowVisible(popup);
    if (!wanted) {
        if (clipboardListening&&popup) RemoveClipboardFormatListener(popup);
        clipboardListening=false;
        clipboardSequence=0;
    } else if (!clipboardListening) {
        clipboardSequence=GetClipboardSequenceNumber();
        clipboardListening=clipboardSequence&&AddClipboardFormatListener(popup);
    }
}

void TextService::clipboardChanged() noexcept {
    try {
        auto panel=clipboardPanel;
        const auto store=clipboardStore;
        if (!clipboardListening||!panel||panel->splitEntry||!store) return;
        const auto sequence=GetClipboardSequenceNumber();
        if (!sequence||sequence==clipboardSequence) return;
        clipboardSequence=sequence;
        const auto generation=panel->generation;
        auto current=[&]{return clipboardCurrent(panel,generation);};
        auto* context=panel->owner.get();
        if (!current()) return;
        auto foreground=clipboardForeground(context);
        if (!foreground||!current()) return;
        auto allowed=[&] {
            if (!current()||clipboardForeground(context)!=foreground||!current()||
                GetClipboardSequenceNumber()!=sequence) return false;
            return runSynchronousEdit(context,TF_ES_READ,[&](TfEditCookie cookie) {
                return current()&&SUCCEEDED(clipboardScope(context,cookie,true))&&current()?S_OK:E_ABORT;
            })==S_OK&&current()&&GetClipboardSequenceNumber()==sequence;
        };
        if (!allowed()) return;
        const auto now=wangshu::WindowsPersonalStore::learningNow();
        const bool recorded=store->record([&]() -> std::optional<std::string> {
            if (!allowed()) return {};
            auto text=wangshu::readClipboardText(foreground,true);
            if (!text||!allowed()) return {};
            return text;
        },now);
        if (!current()) return;
        auto updated=store->read(now);
        if (!current()) return;
        const bool refresh=recorded||updated.revision!=panel->history.revision;
        if (refresh) {
            panel->history=std::move(updated);
            panel->page=0;
            publishClipboard(panel);
        }
    } catch (...) {
        if (clipboardListening&&popup) RemoveClipboardFormatListener(popup);
        clipboardListening=false;
    }
}

bool TextService::clipboardKey(WPARAM key) {
    if (ctrl()||shift()||(GetKeyState(VK_MENU)&0x8000)) return false;
    return (key>='1'&&key<='9')||key==VK_RETURN||key==VK_SPACE||key==VK_NEXT||
           key==VK_PRIOR||key==VK_ESCAPE||key==VK_BACK;
}

void TextService::clipboardKeyDown(const std::shared_ptr<ClipboardPanel>& panel,WPARAM key) {
    if (key==VK_ESCAPE||(key==VK_BACK&&!panel->splitEntry)) {
        clearClipboard();
        status.clear();
        update();
        return;
    }
    if (key==VK_BACK) {
        panel->splitEntry.reset();
        panel->split={};
        panel->page=0;
        publishClipboard(panel);
        return;
    }
    if (key==VK_NEXT||key==VK_PRIOR) {
        const auto count=panel->splitEntry?panel->split.tokens.size():panel->history.items.size();
        const auto step=panel->splitEntry?wangshu::clipboard_edit::SplitPage:wangshu::clipboard_edit::HistoryPage;
        if (key==VK_NEXT&&(panel->page+1)*step<count) ++panel->page;
        else if (key==VK_PRIOR&&panel->page) --panel->page;
        else return;
        publishClipboard(panel);
        return;
    }
    const auto index=key>='1'&&key<='9'?static_cast<size_t>(key-'1'):
        static_cast<size_t>(uiCandidates?uiCandidates->selection():0);
    selectClipboard(displayed,index);
}
