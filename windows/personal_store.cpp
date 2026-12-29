// FileRenameInfoEx declarations start at the Windows 10 RS1 SDK level.
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#ifndef NTDDI_VERSION
#define NTDDI_VERSION 0x0A000002
#endif
#include <new>
#include "personal_store.h"
#include "local_store_io.h"
#include <filesystem>
#include <sstream>
#include <set>
#include <algorithm>
#include <limits>
#include <string_view>
#include <wincrypt.h>
#include "../staging/personal-native/checked_json.h"

namespace wangshu {
namespace {
using namespace local_store_io;
std::wstring normalizedNfc(const std::wstring& input){
    if(input.empty())return input;
    int length=NormalizeString(NormalizationC,input.data(),static_cast<int>(input.size()),nullptr,0);
    if(length<=0)throw std::runtime_error("Unicode normalization is unavailable");
    // The documented initial size is an estimate; retry a bounded larger buffer.
    for(int attempt=0;attempt<4&&length<=65536;attempt++){
        std::wstring out(static_cast<size_t>(length),L'\0');
        int n=NormalizeString(NormalizationC,input.data(),static_cast<int>(input.size()),out.data(),length);
        if(n>0){out.resize(static_cast<size_t>(n));return out;}
        if(GetLastError()!=ERROR_INSUFFICIENT_BUFFER)break;
        length=n<0?-n:length*2+16;
    }
    throw std::runtime_error("Unicode normalization did not complete");
}

bool noncharacter(unsigned point) {
    return (point >= 0xfdd0 && point <= 0xfdef) || (point & 0xffff) >= 0xfffe;
}

// Win32 NFC rejects Unicode noncharacters. In a personal word they
// separate normalization runs, and must round-trip as complete scalars.
std::wstring personalWordNfc(const std::wstring& input) {
    std::wstring out;
    size_t run = 0;
    for (size_t i = 0; i < input.size();) {
        const size_t start = i;
        unsigned point = input[i++];
        if (point >= 0xd800 && point <= 0xdfff) {
            if (point > 0xdbff || i == input.size() || input[i] < 0xdc00 || input[i] > 0xdfff)
                throw std::runtime_error("Invalid UTF16 word");
            point = 0x10000 + ((point - 0xd800) << 10) + (input[i++] - 0xdc00);
        }
        if (!noncharacter(point)) continue;
        if (start > run) out += normalizedNfc(input.substr(run, start - run));
        out.append(input, start, i - start);
        // A finalized prefix above 400 UTF-16 units cannot fit a 200-scalar word.
        if (out.size() > 400) throw std::runtime_error("Text exceeds limit");
        run = i;
    }
    if (!run) return normalizedNfc(input);
    if (run < input.size()) out += normalizedNfc(input.substr(run));
    return out;
}

std::string normalizedWord(const std::string& word) {
    PersonalData::validateText(word,1024*1024,false);
    auto units=wangshu::utf16(word);
    auto nfc=personalWordNfc(std::wstring(units.begin(),units.end()));
    return wangshu::utf8(std::u16string(nfc.begin(),nfc.end()));
}

std::string_view trimAscii(std::string_view value) {
    while(!value.empty()&&static_cast<unsigned char>(value.front())<=32)value.remove_prefix(1);
    while(!value.empty()&&static_cast<unsigned char>(value.back())<=32)value.remove_suffix(1);
    return value;
}

bool equalAsciiFold(std::string_view value,std::string_view lowercase) {
    if(value.size()!=lowercase.size())return false;
    return std::equal(value.begin(),value.end(),lowercase.begin(),[](char actual,char expected){
        return (actual>='A'&&actual<='Z'?actual+('a'-'A'):actual)==expected;
    });
}
// Only word values require Win32 normalization. The input has already passed
// strict UTF-8 validation. Phrases and emoji do not change recovery selection.
bool hasSpecialWord(const PersonalData& data) {
    for (const auto& word : data.words) {
        if (word.text.find_first_of("\xef\xf0\xf1\xf2\xf3\xf4") == std::string::npos) continue;
        const auto units = wangshu::utf16(word.text);
        for (size_t i = 0; i < units.size(); ++i) {
            unsigned point = units[i];
            if (point >= 0xd800 && point <= 0xdbff) {
                if (i + 1 == units.size()) throw std::runtime_error("Invalid word");
                point = 0x10000 + ((point - 0xd800) << 10) + (units[++i] - 0xdc00);
            }
            if (noncharacter(point)) return true;
        }
    }
    return false;
}

template<class Feed>
std::string sha256(Feed feed, HCRYPTPROV borrowed = 0) {
    struct Digest {
        HCRYPTPROV owned = 0;
        HCRYPTHASH hash = 0;
        ~Digest() {
            if (hash) CryptDestroyHash(hash);
            if (owned) CryptReleaseContext(owned, 0);
        }
    } digest;
    if ((!borrowed && !CryptAcquireContextW(&digest.owned, nullptr, nullptr, PROV_RSA_AES, CRYPT_VERIFYCONTEXT)) ||
            !CryptCreateHash(borrowed ? borrowed : digest.owned, CALG_SHA_256, 0, 0, &digest.hash))
        throw std::runtime_error("无法核对故障文件指纹");
    feed(digest.hash);
    BYTE result[32];
    DWORD length=sizeof(result);
    if(!CryptGetHashParam(digest.hash,HP_HASHVAL,result,&length,0)||length!=sizeof(result))
        throw std::runtime_error("无法确认故障文件指纹");
    return std::string(reinterpret_cast<const char*>(result),length);
}

std::string digestBytes(const std::string& bytes, HCRYPTPROV borrowed = 0) {
    return sha256([&](HCRYPTHASH hash) {
        if (bytes.size() > 1024 * 1024 + 128 ||
                !CryptHashData(hash, reinterpret_cast<const BYTE*>(bytes.data()),
                               static_cast<DWORD>(bytes.size()), 0))
            throw std::runtime_error("无法核对词库内容");
    }, borrowed);
}

std::string hashImportFile(const std::wstring& path){
    // Oversized damaged files remain eligible for repair. Hash in chunks
    // instead of storing unbounded contents in a preview.
    Handle source(CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,
                             FILE_FLAG_SEQUENTIAL_SCAN,nullptr));
    if(source.value==INVALID_HANDLE_VALUE)throw std::runtime_error("无法核对故障文件");
    return sha256([&](HCRYPTHASH hash) {
        BYTE buffer[16384];
        DWORD read = 0;
        do {
            if (!ReadFile(source.value, buffer, sizeof(buffer), &read, nullptr) ||
                    (read && !CryptHashData(hash, buffer, read, 0)))
                throw std::runtime_error("无法读取完整的故障文件");
        } while (read);
    });
}

std::optional<PersonalData> decodeImportBase(const std::string& bytes){
    try{return PersonalData::parse(bytes,normalizedWord);}
    catch(const std::bad_alloc&){throw;}
    catch(const std::exception&){return std::nullopt;}
}

// An unmarked word file rejected by old Windows clients must not silently
// displace their working backup. Bind new writes to the exact file (including
// its identity across rename), not to the word values, timestamp or path.
const std::string proofHeader = "Wangshu-personal-NFC-1\n";
std::wstring proofPath(const std::wstring& path) { return path + L".nfc-v1"; }

std::string wordFileId(const BY_HANDLE_FILE_INFORMATION& id, const std::string& bytes) {
    if (!id.nFileIndexLow && !id.nFileIndexHigh)
        throw std::runtime_error("无法核对个人词库文件身份");
    std::string key;
    for (DWORD part : {id.dwVolumeSerialNumber, id.nFileIndexHigh, id.nFileIndexLow,
                       id.ftCreationTime.dwHighDateTime, id.ftCreationTime.dwLowDateTime}) {
        key += std::to_string(part);
        key += ':';
    }
    return digestBytes(key + bytes);
}

std::string readProof(const std::wstring& file) {
    const auto name = proofPath(file);
    if (!metadata(name).exists) return {};
    auto proof = readBytes(name);
    if (proof.size() != proofHeader.size() + 64 || proof.compare(0, proofHeader.size(), proofHeader))
        throw std::runtime_error("词库版本标记异常，请保留全部文件后核对");
    return proof.substr(proofHeader.size());
}

bool includesProof(const std::string& proof, const std::string& id) {
    return proof.size() == 64 && (proof.compare(0, 32, id) == 0 || proof.compare(32, 32, id) == 0);
}

bool verifiedWordFile(const std::wstring& file, const std::string& bytes) {
    auto proof = readProof(file);
    if (proof.empty()) return false;
    BY_HANDLE_FILE_INFORMATION id{};
    if (readBytes(file, &id) != bytes) throw std::runtime_error("个人词库已变化，请刷新");
    return includesProof(proof, wordFileId(id, bytes));
}

bool chooseLegacyBackup(const std::wstring& file, const PersonalData& main, const std::string& bytes,
                        const std::optional<PersonalFileState>& backup) {
    if (!backup || backup->hashed || !hasSpecialWord(main)) return false;
    const auto previous = decodeImportBase(backup->content);
    if (!previous || hasSpecialWord(*previous)) return false;
    return !verifiedWordFile(file, bytes);
}

// Only a user-confirmed new special-word write needs a receipt. Preserve
// authority for the currently published file if the next rename fails.
void stageWordProof(const std::wstring& file, const OwnedTemporary& next, const std::string& bytes) {
    const auto proof = readProof(file);
    std::string previous(32, '\0');
    if (!proof.empty() && metadata(file).exists && metadata(file).size <= 1024 * 1024) {
        BY_HANDLE_FILE_INFORMATION id{};
        const auto original = readBytes(file, &id);
        const auto current = wordFileId(id, original);
        if (includesProof(proof, current)) previous = current;
    }
    BY_HANDLE_FILE_INFORMATION id{};
    if (!GetFileInformationByHandle(next.handle.value, &id))
        throw std::runtime_error("无法核对新词库身份，保存已取消");
    const auto value = previous + wordFileId(id, bytes);
    const auto name = proofPath(file);
    OwnedTemporary staged(name + L"." + uniqueSuffix() + L".tmp");
    staged.write(proofHeader + value);
    staged.publish(name, !proof.empty());
    if (readProof(file) != value) throw std::runtime_error("无法核对新词库版本，保存已取消");
}

// Before a newly supported main file rotates a legacy readable backup,
// retain the exact previous bytes. Existing archives are never overwritten.
void retainLegacyBackup(const std::wstring& file) {
    const auto backup = file + L".bak";
    if (!metadata(backup).exists) return;
    const auto bytes = readBytes(backup);
    auto data = decodeImportBase(bytes);
    if (data && hasSpecialWord(*data)) return;
    const auto hash = digestBytes(bytes);
    std::wstring name = file + L".legacy-";
    for (unsigned char c : hash) {
        name += L"0123456789abcdef"[c >> 4];
        name += L"0123456789abcdef"[c & 15];
    }
    name += L".json";
    if (!metadata(name).exists) {
        OwnedTemporary retained(file + L"." + uniqueSuffix() + L".tmp");
        retained.write(bytes);
        retained.publish(name, false);
    }
    if (readBytes(name) != bytes || readBytes(backup) != bytes)
        throw std::runtime_error("旧版词库备份未能核实，保存已取消");
}

// A replacement or in-place edit can retain both length and LastWriteTime.
// A missing change clock disables reuse; commits still re-read the exact bytes.
std::string personalGeneration(const std::wstring& path) {
    Handle file(CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES,
                            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                            nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
    if (file.value == INVALID_HANDLE_VALUE) {
        const auto error = GetLastError();
        return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND ? "-" : "";
    }
    BY_HANDLE_FILE_INFORMATION id{};
    FILE_BASIC_INFO basic{};
    if (!GetFileInformationByHandle(file.value, &id) ||
        (!id.nFileIndexHigh && !id.nFileIndexLow) ||
        !GetFileInformationByHandleEx(file.value, FileBasicInfo, &basic, sizeof(basic)) ||
        !basic.ChangeTime.QuadPart) return {};
    return std::to_string(id.dwVolumeSerialNumber) + ":" + std::to_string(id.nFileIndexHigh) +
           ":" + std::to_string(id.nFileIndexLow) + ":" + std::to_string(basic.ChangeTime.QuadPart) +
           ":" + std::to_string(basic.LastWriteTime.QuadPart) + ":" +
           std::to_string(id.nFileSizeHigh) + ":" + std::to_string(id.nFileSizeLow);
}

std::string personalStamp(const std::wstring& path, bool watchProof) {
    const auto main = personalGeneration(path);
    const auto backup = personalGeneration(path + L".bak");
    const auto proof = watchProof ? personalGeneration(proofPath(path)) : "-";
    if (main.empty() || backup.empty() || proof.empty()) return {};
    return main + "/" + backup + "/" + proof;
}

// Only explicit dictionary imports use this path. A conflicting reader must
// fail before either the restore archive or the canonical file is published.
// Existing compatible readers retain the old file. No share-write window
// between the access check and the rename of the staged file.
class ImportDestination {
    std::optional<Handle> reservation_, readGuard_;
    std::vector<DWORD_PTR> rename_;
    DWORD requestSize_ = 0;
public:
    explicit ImportDestination(const std::wstring& path) {
        if (!metadata(path).exists) return;
        reservation_.emplace(CreateFileW(path.c_str(), GENERIC_READ | DELETE, FILE_SHARE_READ,
            nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
        BY_HANDLE_FILE_INFORMATION info{};
        DWORD flags = 0;
        const HANDLE h = reservation_->value;
        if (h == INVALID_HANDLE_VALUE || GetFileType(h) != FILE_TYPE_DISK ||
                !GetFileInformationByHandle(h, &info) ||
                (info.dwFileAttributes & (FILE_ATTRIBUTE_READONLY | FILE_ATTRIBUTE_REPARSE_POINT)))
            throw std::runtime_error("本机词库或备份正被占用或无法替换，请核对后重新预览");
        if (!GetVolumeInformationByHandleW(h, nullptr, 0, nullptr, nullptr, &flags, nullptr, 0) ||
                !(flags & FILE_SUPPORTS_POSIX_UNLINK_RENAME))
            throw std::runtime_error("本机卷不支持受保护的词库替换，未导入");
        readGuard_.emplace(CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE,
            nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
        if (readGuard_->value == INVALID_HANDLE_VALUE)
            throw std::runtime_error("无法保护本机词库或备份，未导入");
        // Prepare both rename requests up front, including all allocation.
        const auto name = std::filesystem::absolute(path).wstring();
        if (name.empty() || name.size() >= 32768)
            throw std::runtime_error("词库路径无效，未导入");
        const DWORD length = static_cast<DWORD>(name.size() * sizeof(wchar_t));
        requestSize_ = sizeof(FILE_RENAME_INFO) + length;
        rename_.resize((requestSize_ + sizeof(DWORD_PTR) - 1) / sizeof(DWORD_PTR));
        auto* request = new (rename_.data()) FILE_RENAME_INFO{};
        request->Flags = FILE_RENAME_FLAG_REPLACE_IF_EXISTS | FILE_RENAME_FLAG_POSIX_SEMANTICS;
        request->FileNameLength = length;
        std::copy(name.begin(), name.end(), request->FileName);
    }

    bool reserved() const { return reservation_.has_value(); }

    void publish(OwnedTemporary& file, const std::wstring& path) {
        if (!reservation_) {
            // A file that appeared after the preview must not be replaced.
            file.publish(path, false);
            return;
        }
        // The target has to permit rename. Keep the independent read guard
        // through publication. This is not a two-file crash transaction.
        reservation_.reset();
        if (!SetFileInformationByHandle(file.handle.value, FileRenameInfoEx, rename_.data(), requestSize_))
            throw std::runtime_error("未能替换本机词库文件，请刷新后核对");
        file.owned = false;
        const HANDLE handle = file.handle.value;
        file.handle.value = INVALID_HANDLE_VALUE;
        if (!CloseHandle(handle))
            throw std::runtime_error("替换后无法确认文件关闭，请刷新后核对");
    }
};

struct ImportDestinations {
    ImportDestination primary, backup;
    explicit ImportDestinations(const std::wstring& path) : primary(path), backup(path + L".bak") {}
};

// Keep the previous backup in place until the new canonical file is published.
// Both files are published from flushed siblings under the store's write lock.
class PendingBackup {
    ImportDestinations* targets_;
    std::wstring backup_;
    std::optional<Handle> existing_;
    std::optional<OwnedTemporary> staged_;
public:
    PendingBackup(const std::wstring& canonical,bool preserveInvalid,const std::string* previous=nullptr,
                  ImportDestinations* targets=nullptr):targets_(targets),backup_(canonical+L".bak"){
        if(!metadata(canonical).exists)return;
        if(preserveInvalid){
            const auto archive=canonical+L"."+uniqueSuffix()+L".invalid";
            if (!CopyFileW(canonical.c_str(), archive.c_str(), TRUE) ||
                    hashImportFile(archive) != hashImportFile(canonical))
                throw std::runtime_error("Cannot verify retained original; restore cancelled");
            return;
        }
        if(!targets_ && metadata(backup_).exists){
            existing_.emplace(CreateFileW(backup_.c_str(),GENERIC_WRITE|DELETE,
                FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,
                FILE_ATTRIBUTE_NORMAL,nullptr));
            if(existing_->value==INVALID_HANDLE_VALUE)
                throw std::runtime_error("Cannot update previous backup; save cancelled");
        }
        staged_.emplace(backup_+L"."+uniqueSuffix()+L".tmp");
        staged_->write(previous?*previous:readBytes(canonical));
    }
    template<class Verify>
    void publishChecked(OwnedTemporary& primary, const std::wstring& path, Verify verify) {
        // Do not replace a backup that first appeared after staging began.
        // A later race is handled by the no-replace publish and retainPrevious.
        const bool replaceBackup = targets_ ? targets_->backup.reserved() : existing_.has_value();
        if (staged_ && !replaceBackup && metadata(backup_).exists)
            throw std::runtime_error("Backup appeared during save; refresh before retrying");
        try {
            if (targets_) targets_->primary.publish(primary, path);
            else primary.publish(path);
            verify();
        } catch (...) {
            // A rename transfers ownership before close and readback. The old
            // primary now exists only in staging, even if verification failed.
            if (!primary.owned && staged_) retainPrevious(false);
            throw;
        }
        if (!staged_) return;
        existing_.reset();
        try {
            if (targets_) targets_->backup.publish(*staged_, backup_);
            else staged_->publish(backup_, replaceBackup);
        } catch (...) {
            if (!staged_->owned)
                throw std::runtime_error("Data was saved but backup closure was not confirmed; refresh before retrying");
            retainPrevious(true);
        }
    }
private:
    [[noreturn]] void retainPrevious(bool verified) {
        try {
            staged_->publish(backup_ + L"." + uniqueSuffix() + L".unrotated", false);
        } catch (...) {
            // Do not let cleanup discard the last copy after a second failure.
            staged_->owned = false;
            throw std::runtime_error(verified
                ? "Data was saved but backup rotation was not confirmed. Preserve private .bak.*.tmp or .unrotated files and refresh"
                : "Write unconfirmed. Preserve private .bak.*.tmp or .unrotated files and refresh without retrying");
        }
        throw std::runtime_error(verified
            ? "Data was saved but backup rotation was not confirmed. Previous generation retained in private .bak.*.unrotated file. Refresh before retrying"
            : "Write unconfirmed. Previous generation retained in private .bak.*.unrotated file. Refresh without retrying");
    }
};
}
WindowsPersonalStore::WindowsPersonalStore(std::wstring path):file_(std::move(path)){if(file_.empty())throw std::runtime_error("Personal-data location unavailable");}
std::wstring WindowsPersonalStore::defaultPath(){std::vector<wchar_t> value(32768);DWORD n=GetEnvironmentVariableW(L"LOCALAPPDATA",value.data(),static_cast<DWORD>(value.size()));if(!n||n>=value.size())throw std::runtime_error("LocalAppData is unavailable; built-in input remains available");return (std::filesystem::path(std::wstring(value.data(),n))/L"WangshuIme"/L"personal-v1.json").wstring();}
PersonalData WindowsPersonalStore::normalizeWords(PersonalData data){
    for(auto& word:data.words)word.text=normalizedWord(word.text);
    return PersonalData::parse(data.serialize());
}
PersonalSnapshot WindowsPersonalStore::readUncached()const{
    const bool main = metadata(file_).exists;
    const bool backup = metadata(file_ + L".bak").exists;
    if (main) {
        try {
            const auto bytes = readBytes(file_);
            auto data = PersonalData::parse(bytes, normalizedWord);
            if (backup && hasSpecialWord(data)) {
                const auto previous = inspectFile(file_ + L".bak");
                if (chooseLegacyBackup(file_, data, bytes, previous)) {
                    auto safe = PersonalData::parse(previous->content, normalizedWord);
                    return {safe, safe.serialize(), true, true};
                }
            }
            return {data, data.serialize(), false};
        } catch (const std::bad_alloc&) {
            throw;
        } catch (const std::exception&) {
            if (!backup) throw;
        }
    }
    if (backup) {
        auto data = PersonalData::parse(readBytes(file_ + L".bak"), normalizedWord);
        return {data, data.serialize(), true};
    }
    PersonalData empty;
    return {empty, empty.serialize(), false};
}
// Bind a displayed manual source to a particular file generation as well
// as the canonical entries. Avoid handing the whole dictionary to a worker.
static std::string sourceId(const PersonalSnapshot& snapshot, const std::string& stamp) {
    if (stamp.empty()) return {};
    try {
        return digestBytes(stamp + (snapshot.fromBackup ? "B" : "P") +
                           digestBytes(snapshot.revision));
    } catch (...) {
        // A candidate can still be read. This source cannot authorize learning.
        return {};
    }
}

PersonalSnapshot WindowsPersonalStore::readBound() const {
    const auto before = personalStamp(file_, true);
    auto fresh = readUncached();
    if (!before.empty() && before == personalStamp(file_, true)) {
        fresh.generation = sourceId(fresh, before);
    }
    return fresh;
}

PersonalSnapshot WindowsPersonalStore::read() {
    std::lock_guard<std::mutex> guard(cacheGate_);
    const auto stamp = personalStamp(file_, true);
    if (haveCache_ && !stamp.empty() && stamp == stamp_) return cache_;
    haveCache_ = false;
    auto fresh = readUncached();
    // Don't associate an older snapshot with a newer file generation.
    if (!stamp.empty() && stamp == personalStamp(file_, true)) {
        fresh.generation = sourceId(fresh, stamp);
        cache_ = fresh;
        stamp_ = stamp;
        haveCache_ = true;
    }
    return fresh;
}
PersonalSnapshot WindowsPersonalStore::readFresh() {
    auto fresh = readBound();
    std::lock_guard<std::mutex> guard(cacheGate_);
    haveCache_ = false;
    return fresh;
}
namespace {
std::string fullPersonalBackup(const PersonalData& data);
enum class PersonalWrite { Edit, MergeImport, Restore };
}
static void publishPersonal(const std::wstring& file_, std::mutex& cacheGate_, bool& haveCache_,
                            const PersonalSnapshot& old, const PersonalData& input,
                            ImportDestinations* targets, PersonalWrite mode) {
    const auto data = WindowsPersonalStore::normalizeWords(input);
    const auto bytes = data.serialize();
    const bool special = hasSpecialWord(data);
    // Replacing an unchanged primary would evict the previous distinct backup.
    // Compare the actual bytes too: an empty store can mean no file at all,
    // and a valid older representation can have the same canonical revision.
    if (mode != PersonalWrite::Restore && !old.fromBackup && old.revision == bytes &&
            metadata(file_).exists && readBytes(file_) == bytes &&
            (!special || verifiedWordFile(file_, bytes))) {
        // Keep the same fresh-read contract as a successful publication.
        std::lock_guard<std::mutex> guard(cacheGate_);
        haveCache_ = false;
        return;
    }
    const auto parent = std::filesystem::path(file_).parent_path();
    if (!parent.empty()) std::filesystem::create_directories(parent);
    OwnedTemporary temporary(file_+L"."+uniqueSuffix()+L".tmp");
    temporary.write(bytes);
    PendingBackup backup(file_,old.fromBackup,nullptr,targets);
    if (!old.fromBackup && hasSpecialWord(old.data)) retainLegacyBackup(file_);
    if (special) stageWordProof(file_, temporary, bytes);
    // A V1 .bak cannot be used for an exact restore. Keep a complete
    // recovery file until rotation finishes, only for explicit imports.
    std::optional<OwnedTemporary> recovery;
    if (mode == PersonalWrite::MergeImport && targets && targets->primary.reserved()) {
        const auto previous = fullPersonalBackup(old.data);
        recovery.emplace(file_ + L"." + uniqueSuffix() + L".before-merge.json");
        recovery->write(previous);
    }
    try {
        backup.publishChecked(temporary, file_, [&] {
            {
                std::lock_guard<std::mutex> guard(cacheGate_);
                haveCache_ = false;
            }
            if (readBytes(file_) != bytes || (special && !verifiedWordFile(file_, bytes)))
                throw std::runtime_error("Personal-data save outcome not confirmed; refresh without retrying");
        });
    } catch (...) {
        // The main file may already have changed even if its readback failed.
        if (recovery && !temporary.owned) recovery->owned = false;
        throw;
    }
    if (recovery && !recovery->discard())
        throw std::runtime_error("词库已保存，合并前副本清理未确认，请核对 .before-merge.json 后再操作");
}
void WindowsPersonalStore::writeAtomic(const PersonalSnapshot& old,const PersonalData& input){
    publishPersonal(file_, cacheGate_, haveCache_, old, input, nullptr,
                    old.fromBackup ? PersonalWrite::Restore : PersonalWrite::Edit);
}
PersonalSnapshot WindowsPersonalStore::modify(const std::string& expected,
                                              const std::function<void(PersonalData&)>& action) {
    return modifyChecked(expected, action, nullptr);
}

PersonalSnapshot WindowsPersonalStore::modify(const std::string& expected,
                                              const std::function<void(PersonalData&)>& action,
                                              std::string generation) {
    // Keep our own copy even if a nested operation refreshes the original page.
    return modifyChecked(expected, action, &generation);
}

PersonalSnapshot WindowsPersonalStore::modifyChecked(const std::string& expected,
                                                     const std::function<void(PersonalData&)>& action,
                                                     const std::string* generation) {
    WriteLock guard(file_);
    auto inspect = [&] {
        auto snapshot = generation ? readBound() : readUncached();
        if (generation && (generation->empty() || snapshot.generation != *generation))
            throw std::runtime_error("词库来源已变化或无法核对，请刷新后重新编辑");
        return snapshot;
    };
    auto current = inspect();
    if (current.fromBackup) throw std::runtime_error("请先确认恢复有效备份，再编辑个人数据");
    if (current.revision != expected) throw std::runtime_error("Data changed in another window; refresh before editing");
    auto next = current.data;
    action(next);
    // The named mutex admits recursion. A nested restore can publish the
    // same canonical bytes under a new identity before this edit returns.
    const auto live = inspect();
    if (live.fromBackup || live.revision != current.revision)
        throw std::runtime_error("个人数据已变化，请刷新后重新编辑");
    writeAtomic(current, next);
    return read();
}
PersonalSnapshot WindowsPersonalStore::merge(const PersonalData& source){
    auto checked=normalizeWords(source);
    WriteLock guard(file_);
    auto current=readUncached();
    if(current.fromBackup)throw std::runtime_error("请先确认恢复有效备份，再合并个人数据");
    auto next=current.data.merged(checked);
    writeAtomic(current,next);
    return read();
}
std::optional<PersonalFileState> WindowsPersonalStore::inspectFile(const std::wstring& path){
    auto state=metadata(path);
    if(!state.exists)return std::nullopt;
    if(state.size>1024*1024)return PersonalFileState{hashImportFile(path),true};
    return PersonalFileState{readBytes(path),false};
}
BackupRecoveryPreview WindowsPersonalStore::inspectRecovery(const std::wstring& path){
    BackupRecoveryPreview preview;
    preview.path_=path;
    preview.main_=inspectFile(path);
    preview.backup_=inspectFile(path+L".bak");
    return preview;
}
void WindowsPersonalStore::checkRecovery(const std::wstring& path,const BackupRecoveryPreview& preview){
    if(preview.path_!=path)throw std::runtime_error("恢复预览与当前存储不匹配，请刷新后重新确认");
    auto current=inspectRecovery(path);
    if(preview.main_!=current.main_||preview.backup_!=current.backup_)
        throw std::runtime_error("预览后本机恢复文件已变化，请刷新后重新确认");
}
BackupRecoveryPreview WindowsPersonalStore::previewBackup(const std::string& expected) const{
    WriteLock guard(file_);
    auto current=readUncached();
    if(!current.fromBackup||current.revision!=expected)
        throw std::runtime_error("恢复状态已变化，请刷新后重新确认");
    auto preview=inspectRecovery(file_);
    preview.revision_=expected;
    return preview;
}
PersonalSnapshot WindowsPersonalStore::restoreBackup(const BackupRecoveryPreview& preview){
    WriteLock guard(file_);
    checkRecovery(file_,preview);
    auto current=readUncached();
    if(!current.fromBackup||current.revision!=preview.revision_)
        throw std::runtime_error("恢复状态已变化，请刷新后重新确认");
    writeAtomic(current,current.data);
    return read();
}
PersonalImportPreview WindowsPersonalStore::previewImport(const PersonalData& incoming){
    auto checked=normalizeWords(incoming);
    WriteLock guard(file_);
    PersonalImportPreview preview;
    preview.path_=file_;
    preview.main_=inspectFile(file_);
    preview.backup_=inspectFile(file_+L".bak");
    auto decode=[](const auto& file){
        return file&&!file->hashed?decodeImportBase(file->content):std::nullopt;
    };
    auto current=decode(preview.main_);
    if (current && chooseLegacyBackup(file_, *current, preview.main_->content, preview.backup_)) {
        preview.legacyFallback_ = true;
        current.reset();
    }
    if(!current){
        current=decode(preview.backup_);
        preview.fromBackup_=current.has_value();
    }
    preview.repair_=!current&&(preview.main_||preview.backup_);
    if(preview.repair_)preview.data_=std::move(checked);
    else if(current)preview.data_=current->merged(checked);
    else preview.data_=std::move(checked);
    preview.addedWords_=preview.data_.words.size()-(current?current->words.size():0);
    preview.addedPhrases_=preview.data_.phrases.size()-(current?current->phrases.size():0);
    preview.addedFavorites_=preview.data_.favorites.size()-(current?current->favorites.size():0);
    return preview;
}
PersonalSnapshot WindowsPersonalStore::confirmImport(const PersonalImportPreview& preview){
    if(preview.path_!=file_)throw std::runtime_error("导入预览已失效，请重新选择文件并预览");
    WriteLock guard(file_);
    auto backup=file_+L".bak";
    std::optional<ImportDestinations> targets;
    if (!preview.fromBackup_ && !preview.repair_) targets.emplace(file_);
    if(preview.main_!=inspectFile(file_)||preview.backup_!=inspectFile(backup))
        throw std::runtime_error("预览后本机个人数据已更新，请重新选择文件并预览");
    if(preview.repair_&&preview.backup_){
        auto retained=backup+L"."+uniqueSuffix()+L".invalid";
        if(!CopyFileW(backup.c_str(),retained.c_str(),TRUE))
            throw std::runtime_error("无法保留损坏的备份，修复未写入");
    }
    PersonalSnapshot prior;
    if (preview.main_ && !preview.main_->hashed) {
        auto data = decodeImportBase(preview.main_->content);
        if (data) {
            if (preview.legacyFallback_ != chooseLegacyBackup(file_, *data, preview.main_->content, preview.backup_))
                throw std::runtime_error("词库版本在预览后已变化，请重新确认");
            prior.data = std::move(*data);
            prior.revision = prior.data.serialize();
        }
    }
    prior.fromBackup=preview.fromBackup_||preview.repair_;
    publishPersonal(file_, cacheGate_, haveCache_, prior, preview.data_,
                    targets ? &*targets : nullptr, PersonalWrite::MergeImport);
    auto confirmed=readUncached();
    if(confirmed.fromBackup||confirmed.revision!=preview.data_.serialize())
        throw std::runtime_error("导入结果未确认，请重新打开词库核对");
    return confirmed;
}
namespace {
std::string fullPersonalBackup(const PersonalData& data) {
    // A portable v1 file cannot express the difference between "no favorites"
    // and "favorites were never included". A full backup always says which.
    auto value = checked_json::parse(WindowsPersonalStore::normalizeWords(data).serialize(), 16);
    value["version"] = 2;
    value["favorites"] = data.favorites;
    auto encoded = value.dump();
    // An explicit empty favorites array can push a full V2 backup past the V1 limit.
    if (encoded.size() > 1024 * 1024 && data.favorites.empty()) {
        for (auto& row : value.at("phrases"))
            if (row.contains("shortcut") && row.at("shortcut") == "") row.erase("shortcut");
        encoded = value.dump();
    }
    PersonalData::parse(encoded, normalizedWord);
    return encoded;
}

using RestoreKeys = std::set<std::pair<std::string, std::string>>;
template<class Collection, class Identify>
void countDelta(const Collection& oldItems, const Collection& selected, Identify key,
                size_t& added, size_t& removed) {
    RestoreKeys before;
    for (const auto& item : oldItems) before.insert(key(item));
    for (const auto& item : selected) if (!before.erase(key(item))) ++added;
    removed = before.size();
}

void retainForRestore(const std::wstring& path, const std::string& bytes) {
    OwnedTemporary tmp(path + L"." + uniqueSuffix() + L".tmp");
    tmp.write(bytes);
    tmp.publish(path, false);
    if (readBytes(path) != bytes)
        throw std::runtime_error("无法确认恢复前副本，未替换当前词库");
}
}

void WindowsPersonalStore::exportLegacyNew(const std::wstring& path, const PersonalData& data) {
    auto legacy = data;
    legacy.favorites.clear();
    legacy = normalizeWords(std::move(legacy));
    // Legacy Win32 readers applied NormalizeString to the entire word.
    // Do not label the file compatible if one word would reject the import.
    if (hasSpecialWord(legacy))
        throw std::runtime_error("词条包含旧版 Windows 无法导入的字符。未写入文件，请改用完整 V2 备份。");
    retainForRestore(path, legacy.serialize());
}

void WindowsPersonalStore::exportFullNew(const std::wstring& path, const PersonalData& data) {
    retainForRestore(path, fullPersonalBackup(data));
}

PersonalRestorePreview WindowsPersonalStore::previewExact(const std::string& selectedBytes) {
    if (selectedBytes.size() > 1024 * 1024) throw std::runtime_error("备份超过 1 MiB");
    PersonalRestorePreview plan;
    plan.data_ = PersonalData::parse(selectedBytes, normalizedWord);
    const auto raw = checked_json::parse(selectedBytes, 16);
    if (raw.at("version") != 2 || !raw.contains("favorites") || !raw.at("favorites").is_array())
        throw std::runtime_error("精确恢复需要含收藏列表的完整 V2 JSON。旧版文件请使用合并导入。");
    if (raw.at("words").size() != plan.data_.words.size() ||
        raw.at("phrases").size() != plan.data_.phrases.size() ||
        raw.at("favorites").size() != plan.data_.favorites.size())
        throw std::runtime_error("完整备份包含重复条目，请先核对，未替换。");
    fullPersonalBackup(plan.data_);
    WriteLock guard(file_);
    plan.path_ = file_;
    plan.stamp_ = personalStamp(file_, true);
    plan.main_ = inspectFile(file_);
    plan.backup_ = inspectFile(file_ + L".bak");
    plan.proof_ = inspectFile(proofPath(file_));
    const auto current = readUncached();
    if (current.fromBackup || plan.stamp_.empty() || plan.stamp_ != personalStamp(file_, true))
        throw std::runtime_error("请先核对本机词库，必要时恢复有效备份后再试");
    if (plan.backup_ && plan.backup_->hashed)
        throw std::runtime_error("现有本机备份超限，请先保留原件并核对");
    plan.prior_ = fullPersonalBackup(current.data);
    countDelta(current.data.words, plan.data_.words,
        [](const auto& w) { return std::make_pair(w.pinyin, w.text); }, plan.wordsIn_, plan.wordsOut_);
    countDelta(current.data.phrases, plan.data_.phrases,
        [](const auto& p) { return std::make_pair(p.shortcut, p.text); }, plan.phrasesIn_, plan.phrasesOut_);
    countDelta(current.data.favorites, plan.data_.favorites,
        [](const auto& f) { return std::make_pair(std::string{}, f); }, plan.favoritesIn_, plan.favoritesOut_);
    return plan;
}

PersonalSnapshot WindowsPersonalStore::confirmExact(const PersonalRestorePreview& plan) {
    if (file_ != plan.path_) throw std::runtime_error("恢复目标已变化，请重新预览");
    WriteLock guard(file_);
    ImportDestinations targets(file_);
    const auto verify = [&] {
        if (personalStamp(file_, true) != plan.stamp_ || inspectFile(file_) != plan.main_ ||
                inspectFile(file_ + L".bak") != plan.backup_ ||
                inspectFile(proofPath(file_)) != plan.proof_)
            throw std::runtime_error("预览后词库或备份已变化，请重新预览");
    };
    verify();
    auto current = readUncached();
    if (current.fromBackup || fullPersonalBackup(current.data) != plan.prior_)
        throw std::runtime_error("恢复来源已变化，请重新预览");
    if (plan.main_) {
        const auto saved = file_ + L"." + uniqueSuffix() + L".before-restore";
        retainForRestore(saved + L".json", plan.prior_);
        if (plan.backup_) retainForRestore(saved + L".bak", plan.backup_->content);
    }
    verify();
    publishPersonal(file_, cacheGate_, haveCache_, current, plan.data_, &targets, PersonalWrite::Restore);
    auto confirmed = readUncached();
    if (confirmed.fromBackup || confirmed.revision != plan.data_.serialize())
        throw std::runtime_error("恢复写入后读回不一致，请保留全部文件并停止重试");
    return confirmed;
}

PersonalData WindowsPersonalStore::parseImport(const std::string& bytes){
    if(bytes.size()>1024*1024)throw std::runtime_error("Personal import exceeds 1MiB");
    std::string input=bytes;
    if(input.compare(0,3,"\xef\xbb\xbf")==0)input.erase(0,3);
    auto content=trimAscii(input);
    if(content.empty())throw std::runtime_error("Import is empty");
    if(content.front()=='{'||content.front()=='['){
        auto parsed=PersonalData::parse(input,normalizedWord);
        parsed.serialize(); // Also enforce the file limit on normalized records.
        return parsed;
    }
    PersonalData incoming;
    std::set<std::pair<std::string,std::string>> seen;
    size_t number=0,offset=0;
    bool firstRecord=true;
    while(offset<input.size()){
        auto end=input.find_first_of("\r\n",offset);
        if(end==std::string::npos)end=input.size();
        const auto line=std::string_view(input).substr(offset,end-offset);
        offset=end;
        if(offset<input.size()&&input[offset++]=='\r'&&offset<input.size()&&input[offset]=='\n')++offset;
        ++number;
        try{
            // Validate encoding even in skipped comments; invalid input is never
            // silently repaired or partly imported.
            if(!line.empty()&&!MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,line.data(),static_cast<int>(line.size()),nullptr,0))throw std::runtime_error("Invalid UTF8");
            auto trimmed=trimAscii(line);
            if(trimmed.empty()||trimmed.front()=='#')continue;
            auto tab=line.find('\t');
            if(tab==std::string_view::npos||line.find('\t',tab+1)!=std::string_view::npos)
                throw std::runtime_error("Expected exactly pinyin and text columns");
            auto left=line.substr(0,tab),right=line.substr(tab+1);
            auto leftHeader=trimAscii(left),rightHeader=trimAscii(right);
            bool header=(equalAsciiFold(leftHeader,"pinyin")&&equalAsciiFold(rightHeader,"text"))||
                (leftHeader==u8"拼音"&&rightHeader==u8"词条");
            if(header&&!firstRecord)throw std::runtime_error("Header must precede all data rows");
            firstRecord=false;
            if(header)continue;
            auto key=PersonalData::key(std::string(left));
            auto text=normalizedWord(std::string(right));
            PersonalData::validateText(text,200,false);
            if(seen.emplace(key,text).second){
                if(incoming.words.size()>=2000)throw std::runtime_error("TSV exceeds 2000 unique words");
                incoming.words.push_back({key,text});
            }
        }catch(const std::exception& e){throw std::runtime_error("TSV row "+std::to_string(number)+": "+e.what());}
    }
    if(incoming.words.empty())throw std::runtime_error("TSV contains no words");
    return PersonalData::parse(incoming.serialize());
}
std::string WindowsPersonalStore::readExternal(const std::wstring& path){return readBytes(path);}
void WindowsPersonalStore::exportNew(const std::wstring& path,const PersonalData& data){writeCreated(path,normalizeWords(data).serialize());}
namespace {
using LearningJson=nlohmann::json;
void learningFields(const LearningJson& object,std::initializer_list<const char*> fields){
    if(!object.is_object())throw std::runtime_error("Learning record must be an object");
    for(auto it=object.begin();it!=object.end();++it){bool found=false;for(auto key:fields)if(it.key()==key)found=true;if(!found)throw std::runtime_error("Unknown learning field");}
    for(auto key:fields)if(!object.contains(key))throw std::runtime_error("Missing learning field");
}
unsigned long long learningNumber(const LearningJson& value,unsigned long long maximum){
    if(!value.is_number_integer()||(!value.is_number_unsigned()&&value.get<long long>()<0))throw std::runtime_error("Learning number must be nonnegative integer");
    auto number=value.get<unsigned long long>();if(number>maximum)throw std::runtime_error("Learning number exceeds bound");return number;
}
std::string learningString(const LearningJson& value){if(!value.is_string())throw std::runtime_error("Learning string required");return value.get<std::string>();}
void validLearningTime(unsigned long long now){if(now>static_cast<unsigned long long>(std::numeric_limits<long long>::max()))throw std::runtime_error("Learning timestamp exceeds bound");}
// Terms only: no multiline phrases or invisible directional formatting are learned.
std::string checkedLearningText(const std::string& raw){
    PersonalData::validateText(raw,64,false);if(raw.size()>256)throw std::runtime_error("Learning word exceeds 256 UTF8 bytes");
    auto units=wangshu::utf16(raw);bool visible=false;
    for(size_t i=0;i<units.size();++i){unsigned long cp=units[i];if(cp>=0xd800&&cp<=0xdbff&&i+1<units.size())cp=0x10000+((cp-0xd800)<<10)+(units[++i]-0xdc00);
        if(cp==0x2028||cp==0x2029||cp==0x00ad||cp==0x061c||cp==0x180e||cp==0x200b||cp==0x200e||cp==0x200f||(cp>=0x202a&&cp<=0x202e)||cp==0x2060||(cp>=0x2065&&cp<=0x206f)||cp==0xfeff||(cp>=0xfff9&&cp<=0xfffb))throw std::runtime_error("Learning word contains unsupported invisible formatting");
        if(cp>32&&cp!=0xa0&&cp!=0x1680&&!(cp>=0x2000&&cp<=0x200d)&&cp!=0x202f&&cp!=0x205f&&!(cp>=0x2061&&cp<=0x2064)&&cp!=0x3000&&!(cp>=0xe0020&&cp<=0xe007f))visible=true;
    }
    if(!visible)throw std::runtime_error("Learning word has no visible content");
    auto nfc=normalizedNfc(std::wstring(units.begin(),units.end()));auto value=wangshu::utf8(std::u16string(nfc.begin(),nfc.end()));PersonalData::validateText(value,64,false);if(value.size()>256)throw std::runtime_error("Normalized learning word exceeds byte bound");return value;
}
size_t learningSlot(LearningData& data,const std::string& key,const std::string& text,unsigned long long now){
    for(size_t i=0;i<data.entries.size();++i)if(data.entries[i].key==key&&data.entries[i].text==text)return i;
    if(data.entries.size()>=LearningData::MaxEntries){size_t victim=data.entries.size();for(size_t i=0;i<data.entries.size();++i)if(!data.entries[i].pinned&&(victim==data.entries.size()||LearningData::effective(data.entries[i],now)<LearningData::effective(data.entries[victim],now)))victim=i;
        if(victim==data.entries.size())throw std::runtime_error("All personal ranking slots are pinned; no entry removed");data.entries.erase(data.entries.begin()+static_cast<std::ptrdiff_t>(victim));}
    data.entries.push_back({key,text,0,false,now});return data.entries.size()-1;
}
}
std::string LearningData::candidateKey(const std::string& input) {
    if (input.empty() || input.size() > 128) throw std::runtime_error("Invalid learning key");
    // Keep the existing letter validation, lowercase mapping and 64-letter limit.
    auto letters = PersonalData::key(input);
    if (input.find('\'') == std::string::npos) return letters;
    std::string key;
    size_t consumed = 0;
    for (unsigned char c : input) {
        if (c == '\'') {
            if (key.empty() || key.back() == '\'') throw std::runtime_error("Invalid learning separator");
            key.push_back('\'');
        } else if (c > 32) {
            key.push_back(letters.at(consumed++));
        }
    }
    if (key.back() == '\'') throw std::runtime_error("Invalid trailing learning separator");
    return key;
}
std::string LearningData::candidateText(const std::string& text){return checkedLearningText(text);}
unsigned LearningData::effective(const LearnedCandidate& value,unsigned long long now){validLearningTime(now);auto periods=now<=value.updated?0:(now-value.updated)/DecayMillis;return periods>=8?0:value.count>>static_cast<unsigned>(periods);}
bool LearningData::record(const std::string& input,const std::string& text,unsigned long long now){validLearningTime(now);auto key=candidateKey(input),word=candidateText(text);auto index=learningSlot(*this,key,word,now);auto& value=entries[index];auto count=std::min(MaxCount,effective(value,now)+1);auto time=std::max(now,value.updated);if(value.count==count&&value.updated==time)return false;value.count=count;value.updated=time;return true;}
bool LearningData::pin(const std::string& input,const std::string& text,bool fixed,unsigned long long now){validLearningTime(now);auto key=candidateKey(input),word=candidateText(text);if(!fixed){for(auto it=entries.begin();it!=entries.end();++it)if(it->key==key&&it->text==word){if(!it->pinned)return false;it->pinned=false;if(effective(*it,now)==0)entries.erase(it);return true;}return false;}auto index=learningSlot(*this,key,word,now);auto& value=entries[index];if(value.pinned)return false;value.pinned=true;return true;}
bool LearningData::forget(const std::string& input,const std::string& text){auto key=candidateKey(input),word=candidateText(text);for(auto it=entries.begin();it!=entries.end();++it)if(it->key==key&&it->text==word){entries.erase(it);return true;}return false;}
bool LearningData::pinned(const std::string& input,const std::string& text)const{auto key=candidateKey(input),word=candidateText(text);for(const auto& value:entries)if(value.key==key&&value.text==word)return value.pinned;return false;}
LearningData LearningData::parse(const std::string& bytes,bool* version8){
    if(bytes.empty()||bytes.size()>MaxBytes)throw std::runtime_error("Learning file size is invalid");LearningJson root;
    try {
        root = checked_json::parse(bytes, 8);
    } catch (const LearningJson::exception&) {
        throw std::runtime_error("Malformed learning JSON");
    }
    auto version=root.contains("version")?learningNumber(root["version"],8):0;
    if(version>=7)learningFields(root,{"kind","version","enabled","entries","phraseAssociations","builtinPredictions","cursorPredictions","speechFormat","fuzzyMask","numericPredictions"});
    else if(version==6)learningFields(root,{"kind","version","enabled","entries","phraseAssociations","builtinPredictions","cursorPredictions","speechFormat","fuzzyMask"});
    else if(version==5)learningFields(root,{"kind","version","enabled","entries","phraseAssociations","builtinPredictions","cursorPredictions","speechFormat"});
    else if(version==4)learningFields(root,{"kind","version","enabled","entries","phraseAssociations","builtinPredictions","cursorPredictions"});
    else if(version==3)learningFields(root,{"kind","version","enabled","entries","phraseAssociations","builtinPredictions"});
    else if(version==2)learningFields(root,{"kind","version","enabled","entries","phraseAssociations"});
    else learningFields(root,{"kind","version","enabled","entries"});
    if(!version||learningString(root["kind"])!="wangshu-windows-learning"||!root["enabled"].is_boolean()||!root["entries"].is_array()||root["entries"].size()>MaxEntries)throw std::runtime_error("Unsupported learning schema");
    LearningData out;
    out.enabled=root["enabled"].get<bool>();
    if(version>=2){
        if(!root["phraseAssociations"].is_boolean())throw std::runtime_error("Invalid phrase association setting");
        out.phraseAssociations=root["phraseAssociations"].get<bool>();
    }
    if(version>=3){
        if(!root["builtinPredictions"].is_boolean())throw std::runtime_error("Invalid built-in prediction setting");
        out.builtinPredictions=root["builtinPredictions"].get<bool>();
    }
    if(version>=4){
        if(!root["cursorPredictions"].is_boolean())throw std::runtime_error("Invalid cursor prediction setting");
        out.cursorPredictions=root["cursorPredictions"].get<bool>();
    }
    if(version>=5)out.speechFormat=static_cast<voice_format::Mode>(learningNumber(root["speechFormat"],2));
    if(version>=6)out.fuzzyMask=static_cast<unsigned>(learningNumber(root["fuzzyMask"],fuzzy_pinyin::AllRules));
    // Older Windows profiles applied the ordinary opt-in in math mode too.
    out.numericPredictions=out.builtinPredictions;
    if(version>=7){
        if(!root["numericPredictions"].is_boolean())throw std::runtime_error("Invalid numeric prediction setting");
        out.numericPredictions=root["numericPredictions"].get<bool>();
    }
    std::set<std::pair<std::string,std::string>> seen;
    for(const auto& item:root["entries"]){learningFields(item,{"key","text","count","pinned","updated"});auto key=learningString(item["key"]),text=learningString(item["text"]);if((version<8 && key.find('\'')!=std::string::npos)||key!=candidateKey(key)||text!=candidateText(text)||!item["pinned"].is_boolean()||!seen.emplace(key,text).second)throw std::runtime_error("Noncanonical or duplicate learning entry");auto count=static_cast<unsigned>(learningNumber(item["count"],MaxCount));bool pin=item["pinned"].get<bool>();if(!count&&!pin)throw std::runtime_error("Learning entry has neither weight nor pin");out.entries.push_back({key,text,count,pin,learningNumber(item["updated"],static_cast<unsigned long long>(std::numeric_limits<long long>::max()))});}
    if(version8)*version8=version==8;
    return out;
}
std::string LearningData::serialize(bool forceVersion8)const{
    LearningJson root={{"kind","wangshu-windows-learning"},{"version",1},{"enabled",enabled},{"entries",LearningJson::array()}};for(const auto& value:entries)root["entries"].push_back({{"key",value.key},{"text",value.text},{"count",value.count},{"pinned",value.pinned},{"updated",value.updated}});
    if(phraseAssociations){root["version"]=2;root["phraseAssociations"]=true;}
    if(builtinPredictions){
        root["version"]=3;
        root["phraseAssociations"]=phraseAssociations;
        root["builtinPredictions"]=true;
    }
    if(!cursorPredictions){
        root["version"]=4;
        root["phraseAssociations"]=phraseAssociations;
        root["builtinPredictions"]=builtinPredictions;
        root["cursorPredictions"]=false;
    }
    const bool separateNumeric=numericPredictions!=builtinPredictions;
    const bool version8 = forceVersion8 || std::any_of(entries.begin(), entries.end(), [](const auto& entry) {
        return entry.key.find('\'') != std::string::npos;
    });
    if(speechFormat!=voice_format::Mode::Raw||fuzzyMask||separateNumeric||version8){
        root["version"]=5;
        root["phraseAssociations"]=phraseAssociations;
        root["builtinPredictions"]=builtinPredictions;
        root["cursorPredictions"]=cursorPredictions;
        root["speechFormat"]=static_cast<unsigned>(speechFormat);
    }
    if(fuzzyMask||separateNumeric||version8){
        root["version"]=6;
        root["fuzzyMask"]=fuzzyMask;
    }
    if(separateNumeric||version8){
        root["version"]=version8 ? 8 : 7;
        root["numericPredictions"]=numericPredictions;
    }
    std::string bytes;try{bytes=root.dump();}catch(const LearningJson::exception&){throw std::runtime_error("Invalid learning Unicode");}parse(bytes);return bytes;
}
std::vector<Candidate> LearningData::lookup(const Engine& base,const PersonalData& manual,const std::string& input,size_t page,unsigned long long now)const{
    if(input.empty()||input[0]=='\\'||page>1000)return manual.lookup(base,input,page);std::string key;try{key=candidateKey(input);}catch(...){return manual.lookup(base,input,page);}std::vector<LearnedCandidate> ranked;
    for(const auto& value:entries)if(value.key==key&&(value.pinned||effective(value,now)))ranked.push_back(value);if(ranked.empty())return manual.lookup(base,input,page);
    std::stable_sort(ranked.begin(),ranked.end(),[now](const LearnedCandidate& a,const LearnedCandidate& b){return a.pinned!=b.pinned?a.pinned>b.pinned:effective(a,now)>effective(b,now);});
    size_t needed=(page+1)*9;std::vector<Candidate> values;std::set<std::string> seen;for(const auto& value:ranked)if(seen.insert(value.text).second)values.push_back({value.text,value.pinned?"固定":"个人词频",static_cast<int>(effective(value,now))});
    for(size_t p=0;p<=page&&values.size()<needed;++p){auto chunk=manual.lookup(base,input,p);for(auto& value:chunk)if(seen.insert(value.text).second)values.push_back(std::move(value));if(chunk.size()<9)break;}
    size_t from=page*9;if(from>=values.size())return {};return {values.begin()+static_cast<std::ptrdiff_t>(from),values.begin()+static_cast<std::ptrdiff_t>(std::min(values.size(),needed))};
}
static std::string learningRevision(const BY_HANDLE_FILE_INFORMATION& identity,
                                    const std::string& bytes, bool fromBackup) {
    std::string revision=fromBackup?"backup:":"primary:";
    for(DWORD part:{identity.dwVolumeSerialNumber,identity.nFileIndexHigh,identity.nFileIndexLow,
                    identity.ftCreationTime.dwHighDateTime,identity.ftCreationTime.dwLowDateTime,
                    identity.ftLastWriteTime.dwHighDateTime,identity.ftLastWriteTime.dwLowDateTime}){
        revision+=std::to_string(part);
        revision+=':';
    }
    revision+=bytes;
    return revision;
}
static LearningSnapshot readLearningFile(const std::wstring& path,bool fromBackup){
    BY_HANDLE_FILE_INFORMATION identity{};
    const auto bytes=readBytes(path,&identity);
    bool version8=false;
    auto data=LearningData::parse(bytes,&version8);
    return {std::move(data), learningRevision(identity, bytes, fromBackup), fromBackup, version8};
}
static LearningSnapshot readLearningGeneration(const std::wstring& path){
    const bool main=metadata(path).exists,backup=metadata(path+L".bak").exists;
    if(main){
        try{return readLearningFile(path,false);}
        catch(const std::exception&){if(!backup)throw;}
    }
    if(backup)return readLearningFile(path+L".bak",true);
    return {LearningData{},"missing",false};
}
LearningSnapshot WindowsPersonalStore::readLearningUncached()const{
    const auto path=learningPath();
    auto current=readLearningGeneration(path);
    if(current.version8||!metadata(learningRollbackPath()).exists)return current;

    // Both generations must come from the same rollback window. A hot input
    // path does not wait for a parallel writer; callers can keep basic typing.
    WriteLock guard(path,0);
    current=readLearningGeneration(path);
    if(current.version8)return current;
    if(current.revision=="missing")
        throw std::runtime_error("兼容排序文件缺失，分词恢复副本保留");
    auto preserved=readLearningFile(learningRollbackPath(),false);
    if(!preserved.version8)throw std::runtime_error("分词恢复副本不是新版格式");
    for(const auto& entry:preserved.data.entries){
        if(entry.key.find('\'')==std::string::npos)continue;
        if(current.data.entries.size()==LearningData::MaxEntries)
            throw std::runtime_error("旧版排序加上分词项超过容量；两份文件保留");
        current.data.entries.push_back(entry);
    }
    current.revision.push_back('\0');
    current.revision+=preserved.revision;
    current.usesRollback=true;
    return current;
}
LearningSnapshot WindowsPersonalStore::readLearningFresh()const{return readLearningUncached();}

// Keep only a provider for unkeyed verification. File contents and hash
// objects do not survive a call. Other store operations own their contexts.
struct WindowsPersonalStore::PredictionVerifier {
    HCRYPTPROV handle = 0;
    PredictionVerifier() {
        if (!CryptAcquireContextW(&handle, nullptr, nullptr, PROV_RSA_AES, CRYPT_VERIFYCONTEXT))
            throw std::runtime_error("无法初始化设置校验");
    }
    PredictionVerifier(const PredictionVerifier&) = delete;
    PredictionVerifier& operator=(const PredictionVerifier&) = delete;
    ~PredictionVerifier() { CryptReleaseContext(handle, 0); }
};

PredictionSettings WindowsPersonalStore::readPredictionSettings() const {
    auto switches = [](const LearningData& data) -> PredictionSwitches {
        return {data.builtinPredictions, data.numericPredictions, data.cursorPredictions, data.phraseAssociations};
    };
    const auto path = learningPath();
    // Preserve the original policy for a missing primary and unreadable backup
    // metadata. Never opt into reading text from a backup or a previous hit.
    if (!metadata(path).exists) return {};
    (void)metadata(path + L".bak");
    BY_HANDLE_FILE_INFORMATION identity{};
    const auto bytes = readBytes(path, &identity);
    if (bytes.empty() || bytes.size() > LearningData::MaxBytes) return {};
    auto revision = learningRevision(identity, bytes, false);

    // Reopen and fingerprint the entire current revision on *every* call.
    // Retain four switches and a digest, never raw learning entries in this cache.
    // Publication and commit still compare the full file identity and bytes.
    std::string tag;
    std::optional<PredictionCache> hit;
    {
        std::lock_guard<std::mutex> guard(predictionGate_);
        if (!predictionVerifier_) predictionVerifier_ = std::make_shared<PredictionVerifier>();
        try {
            tag = digestBytes(revision, predictionVerifier_->handle);
        } catch (...) {
            predictionVerifier_.reset();
            predictionCache_.reset();
            throw;
        }
        if (predictionCache_ && predictionCache_->fingerprint == tag) hit = predictionCache_;
    }
    bool version8 = false;
    PredictionSwitches flags;
    if (hit) {
        version8 = hit->version8;
        flags = hit->flags;
    } else {
        flags = switches(LearningData::parse(bytes, &version8));
    }
    // A v1–7 generation can acquire or lose a separate recovery file even
    // while the primary stays byte-identical. Use the original two-file lock.
    if (!version8 && metadata(learningRollbackPath()).exists) {
        auto full = readLearningUncached();
        if (full.fromBackup) return {};
        return {switches(full.data), std::move(full.revision)};
    }
    if (!hit) {
        std::lock_guard<std::mutex> guard(predictionGate_);
        predictionCache_ = PredictionCache{std::move(tag), flags, version8};
    }
    return {flags, std::move(revision)};
}
void WindowsPersonalStore::prepareLearningRollback(const std::string& expected){
    const auto path=learningPath();
    WriteLock guard(path);
    const auto current=readLearningUncached();
    if(current.revision!=expected||current.fromBackup||!current.version8)
        throw LearningDiscarded("排序已变化或不需要准备旧版，请刷新");

    auto legacy=current.data;
    legacy.entries.erase(std::remove_if(legacy.entries.begin(),legacy.entries.end(),[](const auto& entry){
        return entry.key.find('\'')!=std::string::npos;
    }),legacy.entries.end());
    const auto legacyBytes=legacy.serialize();
    const auto preservedBytes=readBytes(path);
    OwnedTemporary projection(path+L"."+uniqueSuffix()+L".tmp");
    OwnedTemporary preserved(learningRollbackPath()+L"."+uniqueSuffix()+L".tmp");
    projection.write(legacyBytes);
    preserved.write(preservedBytes);
    PendingBackup priorRollback(learningRollbackPath(),false);
    // A failure before publishing the projection leaves the original v8
    // primary authoritative. An old build can write only after this step.
    priorRollback.publishChecked(preserved, learningRollbackPath(), [&] {
        if (readBytes(learningRollbackPath()) != preservedBytes)
            throw std::runtime_error("分词恢复副本写入未确认；原排序保留");
    });
    projection.publish(path);
    if(readBytes(path)!=legacyBytes)
        throw std::runtime_error("旧版排序写入未确认；请刷新核对");
}
void WindowsPersonalStore::verifyLearningSource(const LearningWriteGate& gate) const {
    const auto manual = readBound();
    if (manual.fromBackup || manual.generation != gate.sourceId)
        throw LearningSourceChanged("Candidate source changed");
}

void WindowsPersonalStore::writeLearningAtomic(const LearningSnapshot& old,const LearningData& data,const LearningWriteGate* gate){
    if(gate&&gate->current&&!gate->current())throw LearningDiscarded("Learning preparation cancelled");
    const bool forceVersion8=old.usesRollback||(old.version8&&metadata(learningRollbackPath()).exists);
    auto bytes=data.serialize(forceVersion8);auto path=learningPath();auto parent=std::filesystem::path(path).parent_path();if(!parent.empty())std::filesystem::create_directories(parent);OwnedTemporary temporary(path+L"."+uniqueSuffix()+L".tmp");
    try{temporary.write(bytes);
    const auto previous=old.usesRollback&&!old.fromBackup
        ? std::optional<std::string>(old.data.serialize(true)) : std::nullopt;
    PendingBackup backup(path,old.fromBackup,previous?&*previous:nullptr);
    // A successful claim is the publication linearization point. Cancellation
    // after this point does not revoke this already-confirmed selection's save.
    if(gate&&gate->claim&&!gate->claim())throw LearningDiscarded("Learning publication cancelled");
    // Both the user action and the publication gate can reenter the store.
    // Revision includes the file identity, so even a same-content forget is a fence.
    if(!old.fromBackup&&readLearningUncached().revision!=old.revision)
        throw LearningDiscarded("Personal ranking changed during save; refresh before editing");
    // The named lock admits this same thread recursively. A gate callback
    // that changed the dictionary must not publish its stale selection.
    if (gate && !gate->sourceId.empty()) verifyLearningSource(*gate);
    backup.publishChecked(temporary, path, [&] {
        if (readBytes(path) != bytes)
            throw std::runtime_error("Learning save outcome not confirmed; refresh without retrying");
    });
    }catch(const LearningDiscarded& e){std::string message=e.what();if(!temporary.discard())throw std::runtime_error(message+"; temporary cleanup not confirmed, private temporary may remain");throw;}
    catch(const std::exception& e){std::string message=e.what();if(!temporary.discard())message+="; temporary cleanup not confirmed, private temporary may remain";throw std::runtime_error(message);}
    catch(...){if(!temporary.discard())throw std::runtime_error("Learning save failed; temporary cleanup not confirmed, private temporary may remain");throw;}
}
LearningSnapshot WindowsPersonalStore::updateLearning(const std::string& expected,
    const std::function<void(LearningData&)>& action,const LearningWriteGate* gate,bool publishUnchanged){
    WriteLock guard(learningPath());
    if(gate&&gate->current&&!gate->current())throw LearningDiscarded("Learning preparation cancelled");
    auto current=readLearningUncached();
    if(current.revision!=expected)throw LearningDiscarded("Personal ranking changed; refresh before editing");
    if(current.fromBackup)throw LearningDiscarded("Personal ranking uses backup; explicitly restore before editing");
    // The personal manager and the ranking writer have separate locks.
    // A queued automatic selection never waits for the personal manager.
    // Keep the source stable through publication, or retire only its weight.
    std::optional<WriteLock> sourceLock;
    if (gate && !gate->sourceId.empty()) {
        sourceLock.emplace(file_, 0);
        verifyLearningSource(*gate);
    }
    auto next=current.data;
    action(next);
    if(!publishUnchanged&&next.serialize()==current.data.serialize()){
        auto live=readLearningUncached();
        if(live.revision!=current.revision)
            throw LearningDiscarded("Personal ranking changed during edit; refresh before editing");
        return live;
    }
    writeLearningAtomic(current,next,gate);
    return readLearningUncached();
}
LearningSnapshot WindowsPersonalStore::modifyLearning(const std::string& expected,
    const std::function<void(LearningData&)>& action,const LearningWriteGate* gate){
    return updateLearning(expected,action,gate,false);
}
LearningSnapshot WindowsPersonalStore::forgetLearning(const std::string& expected,const std::string& key,
    const std::string& word,const LearningWriteGate* gate){
    // An explicit forget fences off old writers even if the word has no weight yet.
    return updateLearning(expected,[&](LearningData& data){data.forget(key,word);},gate,true);
}
BackupRecoveryPreview WindowsPersonalStore::previewLearningBackup(const std::string& expected) const{
    auto path=learningPath();
    WriteLock guard(path);
    auto current=readLearningUncached();
    if(!current.fromBackup||current.revision!=expected)
        throw std::runtime_error("个人排序恢复状态已变化，请刷新后重新确认");
    auto preview=inspectRecovery(path);
    preview.revision_=expected;
    return preview;
}
LearningSnapshot WindowsPersonalStore::restoreLearningBackup(const BackupRecoveryPreview& preview){
    auto path=learningPath();
    WriteLock guard(path);
    checkRecovery(path,preview);
    auto current=readLearningUncached();
    if(!current.fromBackup||current.revision!=preview.revision_)
        throw std::runtime_error("个人排序恢复状态已变化，请刷新后重新确认");
    writeLearningAtomic(current,current.data);
    return readLearningUncached();
}

namespace {
constexpr char PortableV1[]="WANGSHU-PORTABLE-SETTINGS\t1";
constexpr char PortableV2[]="WANGSHU-PORTABLE-SETTINGS\t2";
constexpr char VoiceSetting[]="keyboard\tvoiceOutputMode\ti\t";
constexpr char BuiltinSetting[]="associations\tbuiltinPredictions\tb\t";
constexpr char CursorSetting[]="associations\tcursorPredictions\tb\t";
constexpr char NumericSetting[]="associations\tnumericPredictions\tb\t";
constexpr char PhraseSetting[]="windows\tphraseAssociations\tb\t";

bool portableBoolean(std::string_view value){
    if(value=="true")return true;
    if(value=="false")return false;
    throw std::runtime_error("Invalid portable setting boolean");
}
}

PortableSettings PortableSettings::parse(const std::string& bytes){
    if(bytes.empty()||bytes.size()>1024)throw std::runtime_error("Invalid portable settings file size");
    std::string_view text(bytes);
    if(text.substr(0,3)=="\xef\xbb\xbf")text.remove_prefix(3);
    // Only ASCII identifiers and scalar values are accepted after an optional BOM.
    auto nextLine=[&]{
        auto pos=text.find('\n');
        auto line=text.substr(0,pos);
        if(pos!=std::string_view::npos&&!line.empty()&&line.back()=='\r')line.remove_suffix(1);
        text.remove_prefix(pos==std::string_view::npos?text.size():pos+1);
        return line;
    };
    const auto header=nextLine();
    const bool hasNumeric=header==PortableV2;
    if(!hasNumeric&&header!=PortableV1)throw std::runtime_error("Unsupported portable settings version");
    std::optional<voice_format::Mode> speech;
    std::optional<bool> builtin,cursor,phrase,numeric;
    while(!text.empty()){
        const auto line=nextLine();
        const auto value=[&](std::string_view id){return line.substr(id.size());};
        const auto setting=[&](std::string_view id){return line.substr(0,id.size())==id;};
        if(setting(VoiceSetting)&&!speech){
            const auto digit=value(VoiceSetting);
            if(digit.size()!=1||digit.front()<'0'||digit.front()>'2')throw std::runtime_error("Invalid voice format");
            speech=static_cast<voice_format::Mode>(digit.front()-'0');
        }else if(setting(BuiltinSetting)&&!builtin)builtin=portableBoolean(value(BuiltinSetting));
        else if(setting(CursorSetting)&&!cursor)cursor=portableBoolean(value(CursorSetting));
        else if(setting(NumericSetting)&&hasNumeric&&!numeric)numeric=portableBoolean(value(NumericSetting));
        else if(setting(PhraseSetting)&&!phrase)phrase=portableBoolean(value(PhraseSetting));
        else throw std::runtime_error("Unknown or duplicate portable setting");
    }
    if(!speech||!builtin||!cursor||(hasNumeric&&!numeric))throw std::runtime_error("Incomplete portable settings backup");
    return {*speech,*builtin,*cursor,phrase,numeric};
}

PortableSettings PortableSettings::from(const LearningData& data){
    return {data.speechFormat,data.builtinPredictions,data.cursorPredictions,data.phraseAssociations,data.numericPredictions};
}

std::string PortableSettings::serialize()const{
    const auto boolean=[](bool value){return value?"true":"false";};
    std::string result=std::string(numericPredictions?PortableV2:PortableV1)+"\n"+VoiceSetting+std::to_string(static_cast<unsigned>(speechFormat))+"\n"+
        BuiltinSetting+boolean(builtinPredictions)+"\n"+CursorSetting+boolean(cursorPredictions)+"\n";
    if(numericPredictions)result+=std::string(NumericSetting)+boolean(*numericPredictions)+"\n";
    if(windowsPhraseAssociations)result+=std::string(PhraseSetting)+boolean(*windowsPhraseAssociations)+"\n";
    parse(result);
    return result;
}

void PortableSettings::apply(LearningData& data)const{
    data.speechFormat=speechFormat;
    data.builtinPredictions=builtinPredictions;
    data.cursorPredictions=cursorPredictions;
    if(numericPredictions)data.numericPredictions=*numericPredictions;
    if(windowsPhraseAssociations)data.phraseAssociations=*windowsPhraseAssociations;
}

void WindowsPersonalStore::exportPortableSettingsNew(const std::wstring& path)const{
    const auto current=readLearningFresh();
    if(current.fromBackup)throw std::runtime_error("Restore the verified local backup before exporting settings");
    const auto bytes=PortableSettings::from(current.data).serialize();
    OwnedTemporary temporary(path+L"."+uniqueSuffix()+L".tmp");
    temporary.write(bytes);
    temporary.publish(path,false);
    if(readBytes(path)!=bytes)throw std::runtime_error("Settings export could not be read back");
}
unsigned long long WindowsPersonalStore::learningNow(){FILETIME time{};GetSystemTimeAsFileTime(&time);unsigned long long ticks=(static_cast<unsigned long long>(time.dwHighDateTime)<<32)|time.dwLowDateTime;constexpr unsigned long long Epoch=116444736000000000ULL;return ticks<Epoch?0:(ticks-Epoch)/10000;}

}
