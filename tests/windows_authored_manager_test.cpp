// Exercises the production manager and file store with a synchronous list/confirmation adapter.
#define WINVER 0x0A00
#define _WIN32_WINNT 0x0A00
#include <windows.h>
#include <filesystem>
#include <functional>
#include <iostream>
#include <map>
#include <string>
#include <vector>

namespace fixture {
int tab=0, cursor=-1, failAt=-1, answer=IDYES;
std::vector<std::wstring> rows;
std::map<HWND,std::wstring> labels;
std::map<HWND,int> choices,checks;
std::function<void()> onConfirm;
std::function<void()> onRead;
UINT dismissMenu(){return 0;}
HWND widget(HWND,int id){return reinterpret_cast<HWND>(static_cast<INT_PTR>(id));}
LRESULT send(HWND control,UINT message,WPARAM option,LPARAM value){
    if(control==widget(nullptr,101)&&message==CB_GETCURSEL)return tab;
    if(message==CB_SETCURSEL){choices[control]=static_cast<int>(option);return option;}
    if(message==CB_GETCURSEL)return choices[control];
    if(message==BM_SETCHECK){checks[control]=static_cast<int>(option);return 0;}
    if(message==BM_GETCHECK)return checks[control];
    if(control==widget(nullptr,102)){
        if(message==LB_RESETCONTENT){rows.clear();cursor=-1;}
        if(message==LB_GETCURSEL)return cursor;
        if(message==LB_ADDSTRING){
            if(static_cast<int>(rows.size())==failAt){failAt=-1;return LB_ERRSPACE;}
            rows.emplace_back(reinterpret_cast<const wchar_t*>(value));
            return static_cast<LRESULT>(rows.size()-1);
        }
    }
    return 0;
}
BOOL label(HWND handle,const wchar_t* text){labels[handle]=text;return TRUE;}
int length(HWND control){return static_cast<int>(labels[control].size());}
int get(HWND control,wchar_t* text,int cap){
    if(onRead){auto action=std::move(onRead);onRead={};action();}
    if(cap<=0)return 0;
    const auto count=labels[control].copy(text,static_cast<size_t>(cap-1));
    text[count]=L'\0';return static_cast<int>(count);
}
int message(HWND,LPCWSTR,LPCWSTR,UINT){if(onConfirm)onConfirm();return answer;}
}
#define GetDlgItem fixture::widget
#define SendMessageW fixture::send
#define MessageBoxW fixture::message
#define SetWindowTextW fixture::label
#define GetWindowTextLengthW fixture::length
#define GetWindowTextW fixture::get
#define EnableWindow(...) TRUE
#define SetFocus(...) nullptr
#define ShowWindow(...) TRUE
#define MoveWindow(...) TRUE
// This fixture owns no real window or foreground focus. An accidental
// clipboard request must stop before querying desktop state.
#define GetForegroundWindow() (static_cast<HWND>(nullptr))
#define RegisterClassExW(...) 0
#define CreateWindowExW(...) (static_cast<HWND>(nullptr))
#define TrackPopupMenu(...) fixture::dismissMenu()
#include "personal_settings.cpp"

namespace {
std::string fixtureProtection(const std::string& bytes){return bytes;}

void clipboardSetting(const std::filesystem::path& directory,const std::string& scenario){
    std::filesystem::create_directory(directory);
    fixture::tab=3;fixture::onConfirm={};fixture::answer=IDYES;fixture::rows.clear();
    fixture::labels.clear();fixture::choices.clear();fixture::checks.clear();
    App app;
    const auto path=(directory/L"clipboard-test.dat").wstring();
    const wangshu::ClipboardStore::Protection protection{fixtureProtection,fixtureProtection};
    app.clipboard=std::make_unique<wangshu::ClipboardStore>(path,protection);
    auto independent=wangshu::ClipboardStore(path,protection);
    const auto now=app.now();
    const bool enable=scenario=="enable"||scenario=="enable-other-days";
    const auto day=24ULL*60*60*1000;
    independent.configure(independent.read(now).revision,true,30,now);
    independent.record([](){return "old synthetic item";},now-2*day);
    independent.record([](){return "old pinned synthetic item";},now-2*day);
    auto history=independent.read(now);
    for(const auto& entry:history.items)if(entry.text=="old pinned synthetic item")
        independent.pin(history.revision,entry.id,true,now);
    if(enable)independent.configure(independent.read(now).revision,false,30,now);
    app.reloadClipboard();
    auto expected=independent.read(now);
    if(enable)fixture::checks[app.item(ClipboardEnabled)]=BST_CHECKED;
    else fixture::choices[app.item(ClipboardRetention)]=0; // one day
    if(scenario=="cancel")fixture::answer=IDNO;
    if(scenario=="view-switch")fixture::onConfirm=[](){fixture::tab=0;};
    if(scenario=="view-roundtrip"){
        app.store=std::make_unique<wangshu::WindowsPersonalStore>((directory/L"personal-test.json").wstring());
        fixture::onConfirm=[&](){
            fixture::tab=0;app.loadSafely();
            fixture::tab=3;app.loadSafely();
        };
    }
    if(scenario=="enable-other-days"||scenario=="shorten-other-off"){
        fixture::onConfirm=[&](){
            const unsigned days=enable?7:30;
            independent.configure(independent.read(now).revision,false,days,now);
            expected=independent.read(now);
            app.reloadClipboard();
        };
    }
    if(scenario=="retention-only")fixture::checks[app.item(ClipboardEnabled)]=BST_UNCHECKED;
    if(scenario=="enable")fixture::choices[app.item(ClipboardRetention)]=0; // unrelated uncommitted control
    const bool shorten=scenario=="shorten"||scenario=="retention-only";
    try{app.configureClipboard(enable);}catch(const std::exception&){
        if(scenario!="enable-other-days"&&scenario!="shorten-other-off")throw;
    }
    if(shorten){
        expected.retentionDays=1;
        expected.items.erase(std::remove_if(expected.items.begin(),expected.items.end(),
            [](const auto& item){return !item.pinned;}),expected.items.end());
    }
    if(scenario=="enable")expected.recording=true;
    const auto got=wangshu::ClipboardStore(path,protection).read(now);
    if(got.recording!=expected.recording||got.retentionDays!=expected.retentionDays||
       got.items.size()!=expected.items.size())throw std::runtime_error("reopened permission, retention or item count differs");
    for(size_t i=0;i<got.items.size();++i){
        const auto& a=got.items[i];const auto& b=expected.items[i];
        if(a.id!=b.id||a.text!=b.text||a.pinned!=b.pinned||a.copiedAt!=b.copiedAt)
            throw std::runtime_error("protected synthetic entry changed");
    }
    fixture::onConfirm={};
}
}


// A second window may restore identical words while a control supplies
// its text or while the user is confirming a deletion. The UI must retire
// that intent, yet a new selection in the refreshed list must still work.
static void entryGenerationCase(const std::filesystem::path& dir, int tab,
                                const std::string& operation, const std::string& change) {
    using wangshu::PersonalData;
    using wangshu::WindowsPersonalStore;
    if (!std::filesystem::create_directory(dir)) throw std::runtime_error("fixture already exists");
    fixture::tab = tab;
    fixture::cursor = fixture::failAt = -1;
    fixture::answer = IDYES;
    fixture::onConfirm = {};
    fixture::onRead = {};
    fixture::rows.clear();
    fixture::labels.clear();
    fixture::choices.clear();
    fixture::checks.clear();
    const auto file = (dir / L"entries.json").wstring();
    App app;
    app.store = std::make_unique<WindowsPersonalStore>(file);
    WindowsPersonalStore writer(file);
    const auto glyph = wangshu::emoji_catalog::Entries[0].text;
    PersonalData initial;
    initial.words = {{"wan", "first"}};
    initial.phrases = {{"wa", "line A\nline B"}};
    if (operation == "unpin") initial.setFavorite(glyph, true);
    writer.modify(writer.readFresh().revision, [&](auto& data) { data = initial; });
    auto open = [&] {
        app.loadSafely();
        if (app.readError || app.snapshot.generation.empty()) throw std::runtime_error("no displayed source");
        if (operation == "add") app.newEntry();
        else {
            fixture::cursor = 0;
            app.select();
        }
        if (operation == "edit" || operation == "add") {
            fixture::labels[app.item(Key)] = L"qing";
            fixture::labels[app.item(Text)] = L"edited";
        }
    };
    open();
    const auto source = app.snapshot.generation;
    const auto backup = (dir / L"reviewed-v2.json").wstring();
    WindowsPersonalStore::exportFullNew(backup, initial);
    const auto bytes = WindowsPersonalStore::readExternal(backup);
    const bool current = change == "fresh" || change == "noop" || change == "preview";
    const bool replacement = change == "restore" || change == "rebuild" ||
                             change == "roundtrip" || change == "different";
    auto expected = initial;
    bool reached = false;
    auto interrupt = [&] {
        if (change == "unbound") app.snapshot.generation.clear();
        if (change == "noop") writer.modify(initial.serialize(), [](auto&) {});
        if (change == "preview") (void)writer.previewExact(bytes);
        if (change == "restore") writer.confirmExact(writer.previewExact(bytes));
        if (change == "rebuild" || change == "roundtrip" || change == "different") {
            if (change == "rebuild") expected = PersonalData{};
            else expected.words.front().text = "other";
            auto result = writer.modify(initial.serialize(), [&](auto& data) { data = expected; });
            if (change != "different") {
                expected = initial;
                writer.modify(result.revision, [&](auto& data) { data = expected; });
            }
        }
        const auto actual = writer.readFresh();
        reached = !actual.fromBackup && !actual.generation.empty() && actual.revision == expected.serialize() &&
                  (actual.generation != source) == replacement;
    };
    if (tab == 4 || change == "unbound") interrupt();
    else if (operation == "remove") fixture::onConfirm = interrupt;
    else fixture::onRead = interrupt;
    auto invoke = [&] {
        if (operation == "remove") app.remove();
        else app.save();
    };
    bool rejected = false;
    try { invoke(); } catch (const std::runtime_error&) { rejected = true; }
    fixture::onConfirm = {};
    fixture::onRead = {};
    if (!reached || rejected == current) throw std::runtime_error("unexpected source decision");
    if (!current) {
        if (WindowsPersonalStore(file).readFresh().revision != expected.serialize())
            throw std::runtime_error("retired action altered the restored entries");
        open();
        invoke();
    }
    if (tab == 4) expected.setFavorite(glyph, operation == "pin");
    else if (tab == 1) {
        if (operation == "remove") expected.phrases.clear();
        else if (operation == "add") expected.phrases.push_back({"qing", "edited"});
        else expected.phrases.front() = {"qing", "edited"};
    } else {
        if (operation == "remove") expected.words.clear();
        else if (operation == "add") expected.words.push_back({"qing", "edited"});
        else expected.words.front() = {"qing", "edited"};
    }
    const auto after = WindowsPersonalStore(file).readFresh();
    if (after.fromBackup || after.revision != expected.serialize() || WindowsPersonalStore::readExternal(backup) != bytes)
        throw std::runtime_error("fresh action or supplied backup did not survive reopen");
}

static void nestedGenerationCase(const std::filesystem::path& dir, bool alias) {
    using wangshu::WindowsPersonalStore;
    if (!std::filesystem::create_directory(dir)) throw std::runtime_error("fixture already exists");
    const auto file = (dir / L"nested.json").wstring();
    WindowsPersonalStore store(file), writer(file);
    auto page = store.modify(store.readFresh().revision, [](auto& data) { data.words = {{"wan", "first"}}; });
    const auto initial = page;
    const auto backup = (dir / L"reviewed-v2.json").wstring();
    WindowsPersonalStore::exportFullNew(backup, initial.data);
    const auto plan = writer.previewExact(WindowsPersonalStore::readExternal(backup));
    bool reached = false, rejected = false;
    try {
        store.modify(page.revision, [&](auto& data) {
            writer.confirmExact(plan);
            const auto live = writer.readFresh();
            reached = !initial.generation.empty() && !live.generation.empty() &&
                      live.generation != initial.generation && live.revision == initial.revision;
            if (alias) page = live;
            data.words.clear();
        }, page.generation);
    } catch (const std::runtime_error&) { rejected = true; }
    if (!reached || !rejected || WindowsPersonalStore(file).readFresh().revision != initial.revision)
        throw std::runtime_error("nested restoration was lost");
}

static int entryGenerationChecks(const std::filesystem::path& root) {
    if (!std::filesystem::create_directory(root)) return 2;
    int checks = 0, failed = 0;
    auto run = [&](const std::string& name, auto exercise) {
        ++checks;
        try {
            exercise(root / name);
            std::cout << "PASS " << name << '\n';
        } catch (const std::exception& error) {
            ++failed;
            std::cerr << "FAIL " << name << ": " << error.what() << '\n';
        }
        fixture::onRead = {};
        fixture::onConfirm = {};
    };
    for (int tab : {0, 1, 4}) {
        for (const std::string op : {"edit", "add", "remove", "pin", "unpin"}) {
            if ((tab == 4) != (op == "pin" || op == "unpin")) continue;
            for (const std::string change : {"fresh", "noop", "preview", "unbound", "different",
                                             "restore", "rebuild", "roundtrip"}) {
                run(std::to_string(tab) + "-" + op + "-" + change, [&](const auto& dir) {
                    entryGenerationCase(dir, tab, op, change);
                });
            }
        }
    }
    for (bool alias : {false, true}) {
        run(alias ? "nested-reload" : "nested", [&](const auto& dir) { nestedGenerationCase(dir, alias); });
    }
    std::cout << "ENTRY_GENERATION cases=" << checks << " failed=" << failed << '\n';
    return failed ? 1 : 0;
}

int wmain(int argc,wchar_t** argv){
    if (argc == 3 && std::wstring(argv[1]) == L"--entry-generation")
        return entryGenerationChecks(std::filesystem::absolute(argv[2]));
    if(argc!=2)return 2;
    const auto root=std::filesystem::absolute(argv[1]);
    if(!std::filesystem::create_directory(root))return 2;
    unsigned failures=0,cases=0;
    for(int tab=0;tab<=1;++tab){
        for(const std::string name:{"confirm","cancel","reselect","switch","view-roundtrip","replace","list-failure",
                                   "direct-reload","save","save-reselect","save-roundtrip","save-row-return","add"}){
            ++cases;
            const auto dir=root/(std::to_string(tab)+"-"+name);
            std::filesystem::create_directory(dir);
            fixture::tab=tab;fixture::cursor=-1;fixture::failAt=-1;fixture::answer=IDYES;
            fixture::onConfirm={};fixture::onRead={};fixture::labels.clear();fixture::rows.clear();
            try{
                App app;
                const auto file=(dir/L"authored.json").wstring();
                app.store=std::make_unique<wangshu::WindowsPersonalStore>(file);
                app.store->modify(app.store->readFresh().revision,[](auto& d){
                    d.words={{"tong","first"},{"tong","second"},{"bei","first"}};
                    d.phrases={{"one","line A\nα"},{"two","line B\nβ"},{"three","line C"}};
                });
                app.loadSafely();
                auto choose=[&](int index){fixture::cursor=index;app.select();};
                choose(0);
                auto expected=app.store->readFresh().data;
                auto eraseOriginal=[&](){
                    if(tab==0)expected.words.erase(expected.words.begin());
                    else expected.phrases.erase(expected.phrases.begin());
                };
                if(name=="list-failure"||name=="direct-reload"){
                    fixture::failAt=1;
                    if(name=="list-failure")app.loadSafely();
                    else try{app.reload();}catch(const std::exception&){}
                    if(!app.readError||app.selected!=-1||!fixture::rows.empty())
                        throw std::runtime_error("incomplete rows still addressable");
                    try{app.save();}catch(const std::exception&){}
                    try{app.remove();}catch(const std::exception&){}
                    app.loadSafely();
                    if(app.readError||fixture::rows.size()!=3)throw std::runtime_error("refresh did not recover");
                }else if(name=="save-reselect"||name=="save-roundtrip"||name=="save-row-return"){
                    fixture::labels[app.item(Key)]=tab?L"abc":L"test";
                    fixture::labels[app.item(Text)]=L"edited text";
                    fixture::onRead=[&](){
                        if(name=="save-roundtrip"){
                            fixture::tab=1-tab;app.loadSafely();
                            fixture::tab=tab;app.loadSafely();choose(0);
                        }else if(name=="save-row-return"){
                            choose(1);
                            choose(0);
                        }else choose(1);
                        fixture::labels[app.item(Text)]=L"unconfirmed";
                    };
                    try{app.save();}catch(const std::exception&){}
                }else if(name=="save"||name=="add"){
                    if(name=="add")app.newEntry();
                    fixture::labels[app.item(Key)]=L"test";fixture::labels[app.item(Text)]=L"changed";
                    if(tab==0){
                        if(name=="add")expected.words.push_back({"test","changed"});else expected.words[0]={"test","changed"};
                    }else{
                        if(name=="add")expected.phrases.push_back({"test","changed"});else expected.phrases[0]={"test","changed"};
                    }
                    app.save();
                }else{
                    if(name=="confirm")eraseOriginal();
                    if(name=="cancel")fixture::answer=IDNO;
                    if(name=="reselect"){fixture::onConfirm=[&](){choose(1);};eraseOriginal();}
                    if(name=="switch")fixture::onConfirm=[&](){fixture::tab=1-tab;app.loadSafely();choose(0);};
                    if(name=="view-roundtrip"){
                        fixture::onConfirm=[&](){
                            fixture::tab=1-tab;app.loadSafely();
                            fixture::tab=tab;app.loadSafely();choose(0);
                        };
                    }
                    if(name=="replace"){
                        fixture::onConfirm=[&](){
                            app.store->modify(app.snapshot.revision,[&](auto& d){
                                if(tab==0)d.words[0].text="replacement";else d.phrases[0].text="replacement";
                            });
                            app.loadSafely();choose(0);
                        };
                        if(tab==0)expected.words[0].text="replacement";else expected.phrases[0].text="replacement";
                    }
                    try{app.remove();}catch(const std::exception&){if(name!="replace"&&name!="switch")throw;}
                }
                fixture::onConfirm={};
                if(wangshu::WindowsPersonalStore(file).readFresh().data.serialize()!=expected.serialize())
                    throw std::runtime_error("wrong persisted word or phrase after reopen");
                std::cout<<"PASS ";
            }catch(const std::exception& e){++failures;std::cout<<"FAIL "<<e.what()<<" ";}
            std::cout<<(tab?"phrase ":"word ")<<name<<"\n";
        }
    }
    for(bool reopen:{false,true}){
        ++cases;
        try{
            const auto dir=root/(reopen?"ranking-reopen":"ranking-add");
            std::filesystem::create_directory(dir);
            fixture::tab=2;fixture::onRead={};fixture::onConfirm={};
            App app;
            app.store=std::make_unique<wangshu::WindowsPersonalStore>((dir/L"personal.json").wstring());
            app.loadSafely();app.newEntry();
            fixture::labels[app.item(Key)]=L"test";fixture::labels[app.item(Text)]=L"first";
            if(reopen)fixture::onRead=[&](){
                app.newEntry();
                fixture::labels[app.item(Key)]=L"test";fixture::labels[app.item(Text)]=L"other";
            };
            try{app.save();}catch(const std::exception&){if(!reopen)throw;}
            const auto fresh=app.store->readLearningFresh();
            if(reopen?!fresh.data.entries.empty():
                (fresh.data.entries.size()!=1||fresh.data.entries[0].text!="first"))
                throw std::runtime_error("unexpected persisted ranking entry");
            std::cout<<"PASS ";
        }catch(const std::exception& e){++failures;std::cout<<"FAIL "<<e.what()<<" ";}
        std::cout<<(reopen?"ranking retired new entry":"ranking current new entry")<<"\n";
    }
    for(const std::string scenario:{"enable","shorten","retention-only","cancel","view-switch","view-roundtrip",
                                   "enable-other-days","shorten-other-off"}){
        ++cases;
        try{clipboardSetting(root/("clipboard-"+scenario),scenario);std::cout<<"PASS ";}
        catch(const std::exception& e){++failures;std::cout<<"FAIL "<<e.what()<<" ";}
        std::cout<<"clipboard "<<scenario<<"\n";
    }
    if(failures){
        std::cout<<"failures "<<failures<<"\n";
        return 1;
    }
    std::cout<<"TOTAL "<<cases<<" PASS; production manager with synthetic storage and controls; GUI NOT_RUN\n";
    return 0;
}
