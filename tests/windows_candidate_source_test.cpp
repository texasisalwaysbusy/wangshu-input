// Synthetic Windows source, storage and deferred-click audit. Compile once,
// run --seed followed by --reopen in the SAME private fixture directory.
// Point WANGSHU_CANDIDATE_FIXTURE and all six local environment roots at
// that directory. It must be new and empty for the first process.
// No desktop input, registry, real stores, system clipboard, or speech.
#ifndef WANGSHU_ISOLATED_TSF_HOST
#error Use the existing isolated TSF message-only adapter
#endif
#define main unused_generic_fixture_main
#include "tsf_edit_test.cpp"
#undef main
#include <filesystem>
#include <fstream>
#include <iostream>

struct WindowsPersonalTestAccess {
    static void bind(TextService* s,const std::wstring& path) {
        s->personalStore=std::make_unique<wangshu::WindowsPersonalStore>(path);
    }
    static auto dictionary(TextService* s){ return s->sharedEngine; }
    static auto queue(TextService* s){ return s->learningQueue; }
    static bool matches(TextService* s,const std::string& text) {
        return s->displayed.input=="nihao" && s->displayed.rankingReadable &&
               s->displayed.readable && !s->candidates.empty() &&
               s->candidates.front().text==text &&
               std::count_if(s->candidates.begin(),s->candidates.end(),
                   [&](const auto& v){return v.text==text;})==1;
    }
    static std::string label(TextService* s){return s->candidates.at(0).annotation;}
    static void relabel(TextService* s,const std::string& label){s->candidates.at(0).annotation=label;}
    static bool candidateLearning(TextService* s){return s->displayed.autoLearn;}
    static bool pending(TextService* s){return s->pendingRevision!=0;}
};

namespace candidate_source {
namespace fs=std::filesystem;
using Store=wangshu::WindowsPersonalStore;
using Rank=wangshu::LearningData;
using Man=wangshu::PersonalData;
using Access=WindowsPersonalTestAccess;
constexpr const char* key="nihao";
const std::string native=narrow(L"\u4f60\u597d");
const std::string shortLabel=narrow(L"\u5e38\u7528\u8bed");
const std::string termLabel=narrow(L"\u4e2a\u4eba");
static std::shared_ptr<const wangshu::Engine> warm;

void require(bool yes){if(!yes)throw std::runtime_error("synthetic fixture guard");}
bool ordinary(const fs::path& f) {
    const auto a=GetFileAttributesW(f.c_str());
    return a!=INVALID_FILE_ATTRIBUTES && !(a&FILE_ATTRIBUTE_REPARSE_POINT);
}
void fresh(const fs::path& file,const std::string& content) {
    require(ordinary(file.parent_path()) && !fs::exists(file) && content.size()<=65536);
    auto h=CreateFileW(file.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
    require(h!=INVALID_HANDLE_VALUE);
    DWORD written=0;
    const auto ok=WriteFile(h,content.data(),static_cast<DWORD>(content.size()),&written,nullptr);
    const auto closed=CloseHandle(h);
    require(ok && written==content.size() && closed);
}
const std::string seal="Wangshu synthetic source test v171 only";
fs::path guard(bool seed) {
    const auto here=fs::current_path();
    require(here!=here.root_path() && here.has_root_path() && fs::canonical(here)==here);
    for(auto f=here;f!=here.root_path();f=f.parent_path()){
        require(ordinary(f));
    }
    for(auto* name:{L"WANGSHU_CANDIDATE_FIXTURE",L"LOCALAPPDATA",L"APPDATA",L"HOME",L"USERPROFILE",L"TMP",L"TEMP"}){
        wchar_t value[32768]{};
        auto n=GetEnvironmentVariableW(name,value,32768);
        require(n && n<32768 && fs::canonical(value)==here);
    }
    if(seed)require(fs::is_empty(here));
    else{
        const auto marker=here/L"seed171.ok";
        require(ordinary(marker) && fs::file_size(marker)==seal.size());
        std::ifstream f(marker,std::ios::binary);
        std::string saved(seal.size(),0);
        f.read(saved.data(),saved.size());
        require(f && saved==seal);
    }
    return here;
}

enum class Src{Native,Shortcut,Both,Word};
enum class R{Empty,Pin,Weighted,Expired,ExpiredPin,Forgot,Off};
enum class Change{None,ManualBackup,RankBackup,Before,Queued,Reading,Writing,Unlocked,
                  Erase,Forget,Disable,Label,Private};
struct Case {
    std::string id;
    Src src;
    R r;
    Change change;
    bool write;
    bool grow;
    bool duplicateNative=false;
    bool space=false;
    std::string target()const{return duplicateNative||src==Src::Native?native:"sampleterm";}
    bool shortcut()const{return src==Src::Shortcut||src==Src::Both;}
    bool word()const{return src==Src::Word||src==Src::Both;}
    bool expired()const{return r==R::Expired||r==R::ExpiredPin;}
    bool pinned()const{return r==R::Pin||r==R::ExpiredPin;}
    bool manualBackup()const{return change==Change::ManualBackup;}
    bool rankBackup()const{return change==Change::RankBackup;}
    bool swap()const{return change==Change::Before||change==Change::Queued||
          change==Change::Reading||change==Change::Writing||change==Change::Unlocked;}
    bool clearAfter()const{return shortcut()&&!manualBackup()&&change!=Change::Label;}
    const char* group()const{
        if(change==Change::Label)return "label";
        if(manualBackup()||change==Change::Writing||change==Change::Unlocked||
            change==Change::Erase||change==Change::Reading)return "guard";
        return "contract";
    }
};
const std::vector<Case> cases={
    {"native",Src::Native,R::Empty,Change::None,true,true},
    {"native-short",Src::Shortcut,R::Empty,Change::None,true,false,true},
    {"short",Src::Shortcut,R::Empty,Change::None,true,false},
    {"space-short",Src::Shortcut,R::Empty,Change::None,true,false,false,true},
    {"manual",Src::Word,R::Empty,Change::None,true,true},
    {"manual-short",Src::Both,R::Empty,Change::None,true,true},
    {"all-equal",Src::Both,R::Empty,Change::None,true,true,true},
    {"pin-short",Src::Shortcut,R::Pin,Change::None,true,true},
    {"weighted-short",Src::Shortcut,R::Weighted,Change::None,true,true},
    {"expired-short",Src::Shortcut,R::Expired,Change::None,true,false},
    {"expired-pin-short",Src::Shortcut,R::ExpiredPin,Change::None,true,true},
    {"forget-short",Src::Shortcut,R::Forgot,Change::None,true,false},
    {"off",Src::Word,R::Off,Change::None,true,false},
    {"manual-backup",Src::Word,R::Empty,Change::ManualBackup,true,false},
    {"short-backup",Src::Shortcut,R::Empty,Change::ManualBackup,true,false},
    {"rank-backup",Src::Word,R::Empty,Change::RankBackup,true,false},
    {"before-swap",Src::Word,R::Empty,Change::Before,false,false},
    {"queued-swap",Src::Word,R::Empty,Change::Queued,false,false},
    {"reading-swap",Src::Word,R::Empty,Change::Reading,false,false},
    {"writing-swap",Src::Word,R::Empty,Change::Writing,true,false},
    {"unlocked-swap",Src::Word,R::Empty,Change::Unlocked,true,false},
    {"writing-erase",Src::Word,R::Empty,Change::Erase,true,false},
    {"writing-forget",Src::Shortcut,R::Weighted,Change::Forget,true,false},
    {"writing-disable",Src::Word,R::Empty,Change::Disable,true,false},
    {"queued-private",Src::Word,R::Empty,Change::Private,false,false},
    {"label-short",Src::Shortcut,R::Empty,Change::Label,true,false},
    {"label-native",Src::Native,R::Empty,Change::Label,true,true}
};

void initialize(Store& s,const Case& t) {
    auto m=s.readFresh();
    require(!m.fromBackup&&m.data.words.empty()&&m.data.phrases.empty());
    Man data;
    if(t.word())data.words.push_back({key,t.target()});
    if(t.shortcut())data.phrases.push_back({key,t.target()});
    if(t.manualBackup()){
        fresh(s.path()+L".bak",data.serialize());
        fresh(s.path(),"{corrupt-171");
    }else if(t.word()||t.shortcut())s.merge(data);
    m=s.readFresh();
    require(m.fromBackup==t.manualBackup()&&m.data.serialize()==data.serialize());
    auto old=s.readLearningFresh();
    require(!old.fromBackup&&!old.data.enabled&&old.data.entries.empty());
    Rank d;
    d.enabled=t.r!=R::Off;
    auto now=Store::learningNow();
    if(t.expired())now-=9*Rank::DecayMillis;
    if(t.expired()||t.r==R::Weighted||t.r==R::Forgot)require(d.record(key,t.target(),now));
    if(t.pinned())require(d.pin(key,t.target(),true,now));
    if(t.rankBackup()){
        fresh(s.learningPath()+L".bak",d.serialize());
        fresh(s.learningPath(),"{corrupt-171");
    }else{
        auto saved=s.modifyLearning(old.revision,[&](Rank& write){write=d;});
        if(t.r==R::Forgot)s.forgetLearning(saved.revision,key,t.target());
    }
    auto ready=s.readLearningFresh();
    require(ready.fromBackup==t.rankBackup()&&ready.data.enabled==d.enabled);
    if(t.r==R::Forgot)require(ready.data.entries.empty());
    else require(ready.data.serialize()==d.serialize());
}
bool wait(TextService* s) {
    auto q=Access::queue(s);
    if(!q)return true;
    auto end=GetTickCount64()+6500;
    while((q->stats().pending || q->stats().callbacks) && GetTickCount64()<end)Sleep(5);
    return !q->stats().pending&&!q->stats().callbacks;
}
struct Host {
    TextService* s=new TextService;
    Manager* m=new Manager;
    Context* c=new Context;
    explicit Host(const Store& store) {
        m->supportsUI=true;
        m->document=new DocumentManager(c);
        c->documentManager=m->document;
        c->supportsEditSink=c->supportsStatus=true;
        require(SUCCEEDED(s->ActivateEx(m,917,TF_TMAE_UIELEMENTENABLEDONLY)));
        Access::bind(s,store.path());
        if(!warm)warm=Access::dictionary(s);
        require(warm&&warm==Access::dictionary(s));
        s->OnSetFocus(TRUE);
        require(c->editSink&&c->statusSink);
    }
    ~Host(){
        c->doc.onRead={};
        c->doc.afterWrite={};
        c->afterWriteUnlock={};
        for(auto* edit:c->queued)edit->Release();
        c->queued.clear();
        wait(s);
        s->Deactivate();s->Release();c->Release();m->Release();
    }
    bool press(WPARAM k){
        BOOL claim=FALSE,eaten=FALSE;
        return scriptedTestKeyDown(s,c,k,&claim)==S_OK&&claim&&
               scriptedKeyDown(s,c,k,&eaten)==S_OK&&eaten;
    }
    void type(){
        for(auto k:{'N','I','H','A','O'})require(press(k));
        require(c->doc.value==L"beforenihaoafter"&&m->element&&!Access::queue(s));
    }
    bool choose(){
        ITfCandidateListUIElementBehavior* ui=nullptr;
        require(m->element && SUCCEEDED(m->element->QueryInterface(
            IID_ITfCandidateListUIElementBehavior,reinterpret_cast<void**>(&ui))) && ui);
        UINT selected=99;
        auto h=ui->GetSelection(&selected);
        const auto answer=h==S_OK&&selected==0&&SUCCEEDED(ui->Finalize());
        ui->Release();
        return answer;
    }
};

bool state(Store& s,const Case& t,bool reopen) {
    const auto m=s.readFresh();
    const auto r=s.readLearningFresh();
    const bool changed=t.swap()||t.change==Change::Erase;
    bool manual=m.fromBackup==t.manualBackup() &&
        m.data.words.size()==unsigned(t.word()&&!changed)&&
        m.data.phrases.size()==unsigned((t.shortcut()&&!t.clearAfter())||t.swap());
    if(!m.data.words.empty())manual&=m.data.words[0].pinyin==key&&m.data.words[0].text==t.target();
    if(!m.data.phrases.empty())manual&=m.data.phrases[0].shortcut==key&&m.data.phrases[0].text==t.target();
    bool ranks=r.fromBackup==t.rankBackup()&&r.data.enabled==(t.r!=R::Off&&t.change!=Change::Disable);
    const auto count=t.r==R::Weighted?(t.change==Change::Forget?0u:2u):unsigned(t.expired()||t.grow);
    ranks&=r.data.entries.size()==unsigned(count!=0);
    unsigned effective=0;
    if(!r.data.entries.empty()){
        const auto& row=r.data.entries[0];
        effective=Rank::effective(row,Store::learningNow());
        ranks&=row.count==count&&row.key==key&&row.text==t.target()&&row.pinned==t.pinned()&&
            effective==(t.r==R::Expired?0:count);
    }
    std::cout<<" manual="<<manual<<" rank="<<ranks<<" rows="<<r.data.entries.size()
             <<" effective="<<effective<<" expectedCount="<<count
             <<" manualBackup="<<m.fromBackup<<" rankBackup="<<r.fromBackup;
    if(!reopen)return manual&&ranks;
    // A fresh process loads the actual shared dictionary and retypes the key.
    // No new candidate is accepted. Same text must have the same independent origin.
    Host h(s);
    h.type();
    const bool target=Access::matches(h.s,t.target());
    const auto label=Access::label(h.s);
    const bool present=t.duplicateNative||t.src==Src::Native||(!changed&&t.word())||
        t.swap()||(t.shortcut()&&!t.clearAfter())||t.grow;
    const bool labelOK=t.grow?label==narrow(t.pinned()?L"\u56fa\u5b9a":L"\u4e2a\u4eba\u8bcd\u9891"):
        (t.swap()||(t.shortcut()&&!t.clearAfter()))?label==shortLabel:
        t.word()&&!changed?label==termLabel:
        (label!=termLabel&&label!=shortLabel&&label!=narrow(L"\u4e2a\u4eba\u8bcd\u9891"));
    const bool unchanged=r.revision==s.readLearningFresh().revision&&m.revision==s.readFresh().revision;
    std::cout<<" shown="<<target<<" expectedShown="<<present<<" source="<<labelOK
             <<" stable="<<unchanged;
    return manual&&ranks&&(target==present)&&labelOK&&unchanged;
}

bool run(Store& s,const Case& t){
    initialize(s,t);
    Host h(s);
    h.type();
    require(Access::matches(h.s,t.target()));
    const auto label=Access::label(h.s);
    const bool learned=t.r==R::Weighted||t.pinned();
    const auto source=learned?narrow(t.pinned()?L"\u56fa\u5b9a":L"\u4e2a\u4eba\u8bcd\u9891"):
        t.word()?termLabel:t.shortcut()?shortLabel:label;
    require(label==source);
    const auto start=s.readLearningFresh();
    auto& doc=h.c->doc;
    const auto writes=doc.textWrites;
    int injected=0;
    bool live=true;
    auto change=[&]{
        ++injected;
        try{
            if(t.swap()||t.change==Change::Erase){
                auto m=s.readFresh();
                s.modify(m.revision,[&](Man& data){
                    data.words.clear();
                    if(t.swap())data.phrases.push_back({key,t.target()});
                });
            }else if(t.change==Change::Private)h.c->scope=IS_PASSWORD;
            else if(t.change==Change::Forget)s.forgetLearning(start.revision,key,t.target());
            else if(t.change==Change::Disable)
                s.modifyLearning(start.revision,[](Rank& d){d.enabled=false;});
            else if(t.change==Change::Label)
                Access::relabel(h.s,t.shortcut()?termLabel:shortLabel);
            else live=false;
        }catch(...){live=false;}
    };
    const bool queued=t.change==Change::Queued||t.change==Change::Private;
    const bool dynamic=t.change!=Change::None&&!t.manualBackup()&&!t.rankBackup();
    h.c->deferred=queued;
    if(t.change==Change::Before||t.change==Change::Label)change();
    if(t.change==Change::Reading)doc.onRead=change;
    if(t.change==Change::Unlocked)h.c->afterWriteUnlock=change;
    if(t.change==Change::Writing||t.change==Change::Erase||t.change==Change::Forget||
       t.change==Change::Disable)doc.afterWrite=change;
    const bool candidateLearning=Access::candidateLearning(h.s);
    const bool submitted=t.space?h.press(VK_SPACE):h.choose();
    h.c->deferred=false;
    bool queueOK=true;
    if(queued){
        queueOK=submitted&&h.c->queued.size()==1&&Access::pending(h.s)&&
            doc.textWrites==writes&&!Access::queue(h.s);
        if(queueOK){
            change();
            auto reply=h.c->flush();
            queueOK=reply.size()==1&&FAILED(reply[0]);
        }
    }
    doc.onRead={};doc.afterWrite={};h.c->afterWriteUnlock={};
    require(wait(h.s));
    auto q=Access::queue(h.s);
    const auto stats=q?q->stats():wangshu::LearningQueueStats{};
    const bool wrote=doc.textWrites==writes+int(t.write)&&
        doc.value==(t.write?L"before"+wide(t.target())+L"after":L"beforenihaoafter");
    const bool checked=live&&injected==int(dynamic)&&queueOK&&(!t.write||submitted)&&
        !Access::pending(h.s)&&h.c->queued.empty();
    const bool stable=!t.grow&&t.change!=Change::Disable&&t.change!=Change::Forget?
        s.readLearningFresh().revision==start.revision:true;
    const bool sourceChanged = t.change == Change::Writing || t.change == Change::Unlocked ||
                               t.change == Change::Erase;
    const bool validQueue = stats.sourceChanged == unsigned(sourceChanged) &&
        stats.saved==unsigned(t.grow)&&!stats.failed&&!stats.overflow&&
        !stats.pending&&!stats.callbacks&&!stats.cancelled&&!stats.superseded&&
        (stats.conflicts==0||((t.change==Change::Forget||t.change==Change::Disable)&&stats.conflicts==1));
    std::cout<<" source="<<(learned?"rank":t.word()?"word":t.shortcut()?"shortcut":"native")
             <<" armed="<<candidateLearning<<" hook="<<injected<<" submitted="<<submitted
             <<" ready="<<checked<<" writes="<<(doc.textWrites-writes)
             <<" expectedWrites="<<int(t.write)<<" correctText="<<wrote
             <<" saved="<<stats.saved<<" expectedSaved="<<int(t.grow)<<" conflicts="<<stats.conflicts
             <<" retired="<<stats.sourceChanged<<" errors="<<stats.failed<<" stable="<<stable;
    if(t.clearAfter()){
        auto m=s.readFresh();
        require(m.data.phrases.size()==1);
        s.modify(m.revision,[](Man& d){d.phrases.clear();});
    }
    return state(s,t,false)&&checked&&wrote&&validQueue&&stable;
}

void publicationChecks(const fs::path& here, bool seed) {
    for (int when = 0; when <= 4; ++when) {
        auto room = here / ("synthetic-publication-" + std::to_string(when));
        if (seed) require(fs::create_directory(room));
        require(ordinary(room) && fs::canonical(room) == room);
        for (const auto& item : fs::directory_iterator(room)) {
            require(ordinary(item.path()) && item.is_regular_file() &&
                    fs::hard_link_count(item.path()) == 1);
        }
        Store s((room / L"personal.json").wstring());
        if (seed) {
            s.modify(s.readFresh().revision, [](Man& data) {
                data.words.push_back({key, "sampleterm"});
            });
            const auto source = s.readFresh();
            require(!source.fromBackup && source.generation.size() == 32);
            const auto initial = s.modifyLearning(s.readLearningFresh().revision,
                                                [](Rank& data) { data.enabled = true; });
            auto replace = [&] {
                const auto edited = s.modify(source.revision, [&](Man& data) {
                    if (when != 4) data.words.clear();
                });
                if (when == 3) {
                    // A true A -> B -> A replacement. An unchanged save is a
                    // no-op by design and cannot exercise a generation fence.
                    require(edited.revision != source.revision);
                    s.modify(edited.revision, [&](Man& data) { data = source.data; });
                }
                const auto next = s.readFresh();
                require(!next.generation.empty());
                require((next.generation == source.generation) == (when == 4));
                require((next.revision == source.revision) == (when >= 3));
            };
            wangshu::LearningWriteGate gate{
                [] { return true; },
                [&] {
                    if (when >= 2) replace();
                    return true;
                },
                source.generation
            };
            bool rejected = false;
            try {
                s.modifyLearning(initial.revision, [&](Rank& data) {
                    require(data.record(key, "sampleterm", Store::learningNow()));
                    if (when == 1) replace();
                }, &gate);
            } catch (const wangshu::LearningSourceChanged&) {
                rejected = true;
            }
            require(rejected == (when > 0 && when < 4));
            if (rejected) require(s.readLearningFresh().revision == initial.revision);
        }
        const auto weights = s.readLearningFresh();
        const auto source = s.readFresh();
        require(!weights.fromBackup && !source.fromBackup && weights.data.enabled);
        require(weights.data.entries.size() == size_t(when == 0 || when == 4));
        require(source.data.words.size() == size_t(when == 0 || when >= 3));
        std::cout << "PASS publication " << when << std::endl;
    }
}

int evaluate(const std::string& op){
    const bool seed=op=="--seed";
    require(seed||op=="--reopen");
    const auto here=guard(seed);
    moduleHandle=GetModuleHandleW(nullptr);
    int count=0,failures=0;
    for(const auto& t:cases){
        std::cout<<op<<" "<<t.group()<<" "<<t.id<<std::flush;
        const auto room=here/("synthetic-"+t.id);
        if(seed)require(fs::create_directory(room));
        require(ordinary(room)&&fs::is_directory(room)&&fs::canonical(room)==room);
        if(!seed){
            for(const auto& item:fs::directory_iterator(room))
                require(ordinary(item.path())&&item.is_regular_file()&&fs::hard_link_count(item.path())==1);
        }
        Store s((room/L"personal.json").wstring());
        const bool ok=(seed?run(s,t):state(s,t,true))&&objectCount==0;
        std::cout<<" result="<<(ok?"PASS":"FAIL")<<std::endl;
        ++count;
        if(!ok)++failures;
    }
    publicationChecks(here, seed);
    if(seed)fresh(here/L"seed171.ok",seal);
    std::cout<<"TERMS171 "<<op<<" rows="<<count<<" failures="<<failures<<std::endl;
    return failures?1:0;
}
}
int main(int argc,char** argv){
    if(argc!=2)return 2;
    try{return candidate_source::evaluate(argv[1]);}
    catch(...){std::cerr<<"Incomplete isolated source audit, do not score."<<std::endl;return 2;}
}
