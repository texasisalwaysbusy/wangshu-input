#include "personal_store.h"

#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>

using wangshu::LearningData;
using wangshu::LearningWriteGate;
using wangshu::WindowsPersonalStore;

static void require(bool success,const char* message){
    if(!success)throw std::runtime_error(message);
    std::cout<<"PASS "<<message<<'\n';
}

static std::string read(const std::wstring& path){
    return WindowsPersonalStore::readExternal(path);
}

static bool rejected(const std::function<void()>& operation){
    try{operation();}
    catch(const std::runtime_error&){return true;}
    return false;
}

#ifdef WANGSHU_LEGACY_ROLLBACK_FIXTURE
static void editLegacy(WindowsPersonalStore& store){
    const auto current=store.readLearningFresh();
    require(!current.fromBackup&&current.data.pinned("xian","先"),"old reader loads compatible primary");
    require(current.data.entries.size()==1,"old reader sees exactly one unsegmented entry");
    auto saved=store.modifyLearning(current.revision,[](LearningData& data){
        data.forget("xian","先");
        data.pin("an","安",true,4);
        data.speechFormat=wangshu::voice_format::Mode::Math;
    });
    require(saved.data.pinned("an","安")&&!saved.data.pinned("xian","先"),"old writer changes plain keys");
}
#else
static std::wstring preservedPath(const WindowsPersonalStore& store){
    return store.learningPath()+L".rollback-v8.json";
}

static void writeFixture(const std::wstring& path,const std::string& bytes){
    std::ofstream output(std::filesystem::path(path),std::ios::binary);
    output<<bytes;
    output.close();
    if(!output)throw std::runtime_error("cannot create synthetic learning fixture");
}

static void populate(WindowsPersonalStore& store){
    store.modifyLearning(store.readLearningFresh().revision,[](LearningData& data){
        data.pin("xian","先",true,1);
        data.record("xi'an","先",2);
        data.pin("xi'an","先",true,3);
    });
}

static void prepare(WindowsPersonalStore& store){
    populate(store);
    const auto current=store.readLearningFresh();
    const auto primary=read(store.learningPath());
    require(rejected([&]{store.prepareLearningRollback("stale");})&&
            !std::filesystem::exists(preservedPath(store)),"stale confirmation has no side effects");
    store.prepareLearningRollback(current.revision);
    require(read(preservedPath(store))==primary,"preparation saves exact v8 primary");
    const auto compatibility=LearningData::parse(read(store.learningPath()));
    require(compatibility.pinned("xian","先")&&compatibility.entries.size()==1,
            "preparation publishes the old-readable projection");
    require(store.readLearningFresh().data.pinned("xi'an","先"),"new reader still sees prepared segmented pin");
}

static void checkReturn(WindowsPersonalStore& store){
    const auto baseline=read(store.learningPath());
    const auto preserved=read(preservedPath(store));
    const auto oldBackup=read(store.learningPath()+L".bak");
    const auto returned=store.readLearningFresh();
    require(returned.usesRollback&&returned.data.pinned("an","安")&&!returned.data.pinned("xian","先"),
            "returning reader honors old additions and deletions");
    require(returned.data.pinned("xi'an","先")&&returned.data.entries.back().count==1&&
            returned.data.speechFormat==wangshu::voice_format::Mode::Math,
            "returning reader preserves segmented pin and weight and reads old settings");
    require(read(store.learningPath())==baseline&&read(preservedPath(store))==preserved,
            "returning reader does not change either file");
    const auto edit=[](LearningData& data){data.enabled=true;};
    LearningWriteGate cancelled;
    cancelled.claim=[] { return false; };
    require(rejected([&]{store.modifyLearning(returned.revision,edit,&cancelled);})&&
            read(store.learningPath())==baseline&&read(preservedPath(store))==preserved&&
            read(store.learningPath()+L".bak")==oldBackup,"cancelled first save preserves all rollback material");
    const auto saved=store.modifyLearning(returned.revision,edit);
    require(saved.version8&&!saved.usesRollback&&saved.data.enabled&&saved.data.pinned("xi'an","先"),
            "first confirmed save publishes the merged v8");
    require(LearningData::parse(read(store.learningPath()+L".bak")).pinned("xi'an","先"),
            "new backup has the complete pre-save view");
    store.forgetLearning(saved.revision,"xi'an","先");
    require(store.readLearningFresh().version8&&!store.readLearningFresh().data.pinned("xi'an","先"),
            "removing the final segmented key does not resurrect the prepared copy");
}

static void checkFaults(const std::filesystem::path& root){
    WindowsPersonalStore interrupted((root/L"interrupted").wstring());
    populate(interrupted);
    auto current=interrupted.readLearningFresh();
    const auto primary=read(interrupted.learningPath());
    HANDLE held=CreateFileW(interrupted.learningPath().c_str(),GENERIC_READ,FILE_SHARE_READ,
                            nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
    require(held!=INVALID_HANDLE_VALUE,"synthetic primary is held against replacement");
    const bool failed=rejected([&]{interrupted.prepareLearningRollback(current.revision);});
    CloseHandle(held);
    require(failed&&read(interrupted.learningPath())==primary&&read(preservedPath(interrupted))==primary,
            "interruption after preserving data leaves v8 authoritative");
    interrupted.prepareLearningRollback(interrupted.readLearningFresh().revision);
    require(interrupted.readLearningFresh().usesRollback,"retry after release prepares a usable projection");

    WindowsPersonalStore crowded((root/L"crowded").wstring());
    prepare(crowded);
    LearningData full;
    for(size_t i=0;i<LearningData::MaxEntries;i++)full.pin("an","synthetic-"+std::to_string(i),true,i);
    writeFixture(crowded.learningPath(),full.serialize());
    const auto legacy=read(crowded.learningPath());
    const auto snapshot=read(preservedPath(crowded));
    require(rejected([&]{crowded.readLearningFresh();})&&
            read(crowded.learningPath())==legacy&&read(preservedPath(crowded))==snapshot,
            "capacity conflict preserves both files");
    WindowsPersonalStore corrupt((root/L"damaged").wstring());
    prepare(corrupt);
    writeFixture(preservedPath(corrupt),"broken synthetic rollback snapshot");
    const auto original=read(corrupt.learningPath());
    require(rejected([&]{corrupt.readLearningFresh();})&&read(corrupt.learningPath())==original&&
            read(preservedPath(corrupt))=="broken synthetic rollback snapshot","bad rollback snapshot does not overwrite data");
}
#endif

int wmain(int argc,wchar_t** argv){
    try{
        if(argc!=3)return 2;
        const auto root=std::filesystem::path(argv[2]);
        if(!std::filesystem::is_directory(root))return 2;
        WindowsPersonalStore store((root/L"cycle").wstring());
        const std::wstring command=argv[1];
#ifdef WANGSHU_LEGACY_ROLLBACK_FIXTURE
        if(command!=L"older")return 2;
        editLegacy(store);
#else
        if(command==L"prepare")prepare(store);
        else if(command==L"return")checkReturn(store);
        else if(command==L"faults")checkFaults(root);
        else return 2;
#endif
        return 0;
    }catch(const std::exception& error){
        std::cerr<<"FAIL "<<error.what()<<'\n';
        return 1;
    }
}
