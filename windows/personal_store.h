#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <string>
#include <functional>
#include <mutex>
#include <memory>
#include <optional>
#include "voice_format.h"
#include "fuzzy_pinyin.h"
#include "../staging/personal-native/personal_data.h"

namespace wangshu {
// Local explicit words/phrases plus opt-in bounded confirmed-selection weights.
// No raw keystroke, surrounding-text, clipboard or audio history.
struct PersonalSnapshot {
    PersonalData data;
    std::string revision; // Exact canonical bytes, not a collision-prone revision hash.
    bool fromBackup=false;
    bool legacyFallback=false;
    // Volatile display binding. Never serialized to either user store.
    std::string generation{};
};
struct PersonalFileState {
    std::string content;
    bool hashed=false;
    bool operator==(const PersonalFileState& other)const{return hashed==other.hashed&&content==other.content;}
    bool operator!=(const PersonalFileState& other)const{return !(*this==other);}
};
class PersonalImportPreview {
    friend class WindowsPersonalStore;
    std::wstring path_;
    std::optional<PersonalFileState> main_,backup_;
    PersonalData data_;
    size_t addedWords_=0,addedPhrases_=0,addedFavorites_=0;
    bool repair_=false,fromBackup_=false,legacyFallback_=false;
public:
    const PersonalData& data()const{return data_;}
    size_t addedWords()const{return addedWords_;}
    size_t addedPhrases()const{return addedPhrases_;}
    size_t addedFavorites()const{return addedFavorites_;}
    bool repair()const{return repair_;}
    bool usesLocalBackup()const{return fromBackup_;}
    bool legacyFallback()const{return legacyFallback_;}
};
// An exact restore owns its decoded contents and is never a merge preview.
class PersonalRestorePreview {
    friend class WindowsPersonalStore;
    PersonalRestorePreview() = default;
    std::wstring path_;
    std::string stamp_, prior_;
    std::optional<PersonalFileState> main_, backup_, proof_;
    PersonalData data_;
    size_t wordsIn_ = 0, wordsOut_ = 0, phrasesIn_ = 0, phrasesOut_ = 0;
    size_t favoritesIn_ = 0, favoritesOut_ = 0;
public:
    const PersonalData& data() const { return data_; }
    size_t addedWords() const { return wordsIn_; }
    size_t removedWords() const { return wordsOut_; }
    size_t addedPhrases() const { return phrasesIn_; }
    size_t removedPhrases() const { return phrasesOut_; }
    size_t addedFavorites() const { return favoritesIn_; }
    size_t removedFavorites() const { return favoritesOut_; }
};

class BackupRecoveryPreview {
    friend class WindowsPersonalStore;
    std::wstring path_;
    std::optional<PersonalFileState> main_,backup_;
    std::string revision_;
};
struct LearnedCandidate {std::string key,text;unsigned count=0;bool pinned=false;unsigned long long updated=0;};
struct LearningData {
    static constexpr size_t MaxEntries=256,MaxBytes=128*1024;
    static constexpr unsigned MaxCount=255;
    static constexpr unsigned long long DecayMillis=30ULL*24*60*60*1000;
    bool enabled=false;
    bool phraseAssociations=false; // Explicit opt-in; v1 migration defaults off.
    bool builtinPredictions=false;
    bool numericPredictions=false;
    bool cursorPredictions=true;
    bool predictionsEnabled(bool numericPanel)const{return numericPanel?numericPredictions:builtinPredictions;}
    voice_format::Mode speechFormat=voice_format::Mode::Raw;
    unsigned fuzzyMask=0;
    std::vector<LearnedCandidate> entries;
    static LearningData parse(const std::string& bytes,bool* version8=nullptr);
    std::string serialize(bool forceVersion8=false)const;
    static std::string candidateKey(const std::string& key);
    static std::string candidateText(const std::string& text);
    static unsigned effective(const LearnedCandidate& value,unsigned long long now);
    bool record(const std::string& key,const std::string& text,unsigned long long now);
    bool pin(const std::string& key,const std::string& text,bool value,unsigned long long now);
    bool forget(const std::string& key,const std::string& text);
    bool pinned(const std::string& key,const std::string& text)const;
    std::vector<Candidate> lookup(const Engine& base,const PersonalData& manual,const std::string& key,size_t page,unsigned long long now)const;
};
struct LearningDiscarded:std::runtime_error {using std::runtime_error::runtime_error;};
struct LearningSourceChanged : LearningDiscarded {
    using LearningDiscarded::LearningDiscarded;
};
struct LearningWriteGate {
    std::function<bool()> current; // Preparing may be cancelled without waiting for disk.
    std::function<bool()> claim;   // Linearization point: already-claimed commit may finish.
    std::string sourceId{};         // Nonempty only for a bound automatic selection.
};
struct LearningSnapshot {
    // Revision includes the opened file's identity and exact bytes. A replacement
    // with equal data still invalidates an older write intent.
    static constexpr size_t MaxRevisionBytes=2*(LearningData::MaxBytes+96)+1;
    LearningData data;
    std::string revision;
    bool fromBackup=false;
    bool version8=false;
    bool usesRollback=false;
};

// A projection for prediction checks. It is deliberately not a ranking
// snapshot and cannot be used to update learning data.
struct PredictionSwitches {
    bool builtin = false;
    bool numeric = false;
    bool cursor = false;
    bool phrases = false;
    bool enabled(bool numericPanel) const { return numericPanel ? numeric : builtin; }
};
struct PredictionSettings {
    PredictionSwitches flags;
    std::string revision;
};

struct PortableSettings {
    voice_format::Mode speechFormat=voice_format::Mode::Raw;
    bool builtinPredictions=false;
    bool cursorPredictions=true;
    std::optional<bool> windowsPhraseAssociations;
    std::optional<bool> numericPredictions;
    static PortableSettings parse(const std::string& bytes);
    static PortableSettings from(const LearningData& data);
    std::string serialize()const;
    void apply(LearningData& data)const;
};

class WindowsPersonalStore {
    std::wstring file_;
    std::mutex cacheGate_;
    std::string stamp_;
    PersonalSnapshot cache_;
    bool haveCache_=false;
    struct PredictionCache {
        std::string fingerprint;
        PredictionSwitches flags;
        bool version8;
    };
    struct PredictionVerifier;
    mutable std::shared_ptr<PredictionVerifier> predictionVerifier_;
    mutable std::mutex predictionGate_;
    mutable std::optional<PredictionCache> predictionCache_;
    PersonalSnapshot readUncached()const;
    PersonalSnapshot readBound() const;
    PersonalSnapshot modifyChecked(const std::string& expected,
                                   const std::function<void(PersonalData&)>& action,
                                   const std::string* generation);
    void verifyLearningSource(const LearningWriteGate& gate) const;
    static std::optional<PersonalFileState> inspectFile(const std::wstring& path);
    static BackupRecoveryPreview inspectRecovery(const std::wstring& path);
    static void checkRecovery(const std::wstring& path,const BackupRecoveryPreview& preview);
    std::wstring learningRollbackPath()const{return learningPath()+L".rollback-v8.json";}
    LearningSnapshot readLearningUncached()const;
    LearningSnapshot updateLearning(const std::string& expected,const std::function<void(LearningData&)>& action,
                                    const LearningWriteGate* gate,bool publishUnchanged);
    void writeLearningAtomic(const LearningSnapshot& old,const LearningData& next,const LearningWriteGate* gate=nullptr);
    void writeAtomic(const PersonalSnapshot& old,const PersonalData& next);
public:
    explicit WindowsPersonalStore(std::wstring path=defaultPath());
    static std::wstring defaultPath();
    const std::wstring& path()const{return file_;}
    PersonalSnapshot read();
    // Acceptance must not trust timestamp/size cache metadata as a content revision.
    PersonalSnapshot readFresh();
    std::wstring learningPath()const{return file_+L".learning-v1.json";}
    LearningSnapshot readLearningFresh()const;
    PredictionSettings readPredictionSettings() const;
    void prepareLearningRollback(const std::string& expected);
    LearningSnapshot modifyLearning(const std::string& expected,const std::function<void(LearningData&)>& action,const LearningWriteGate* gate=nullptr);
    LearningSnapshot forgetLearning(const std::string& expected,const std::string& key,const std::string& word,
                                    const LearningWriteGate* gate=nullptr);
    BackupRecoveryPreview previewLearningBackup(const std::string& expected) const;
    LearningSnapshot restoreLearningBackup(const BackupRecoveryPreview& preview);
    static unsigned long long learningNow();
    PersonalSnapshot modify(const std::string& expected,const std::function<void(PersonalData&)>& action);
    // Actions from a displayed page must also match its file generation.
    PersonalSnapshot modify(const std::string& expected, const std::function<void(PersonalData&)>& action,
                            std::string generation);
    PersonalSnapshot merge(const PersonalData& incoming);
    PersonalImportPreview previewImport(const PersonalData& incoming);
    PersonalRestorePreview previewExact(const std::string& selectedBytes);
    PersonalSnapshot confirmExact(const PersonalRestorePreview& preview);
    static void exportLegacyNew(const std::wstring& path, const PersonalData& data);
    static void exportFullNew(const std::wstring& path, const PersonalData& data);
    BackupRecoveryPreview previewBackup(const std::string& expected) const;
    PersonalSnapshot restoreBackup(const BackupRecoveryPreview& preview);
    // Confirm exactly the displayed merge or repair while the original files match.
    PersonalSnapshot confirmImport(const PersonalImportPreview& preview);
    static PersonalData normalizeWords(PersonalData data);
    static PersonalData parseImport(const std::string& bytes);
    static std::string readExternal(const std::wstring& path);
    static void exportNew(const std::wstring& path,const PersonalData& data);
    void exportPortableSettingsNew(const std::wstring& path) const;
};
}
