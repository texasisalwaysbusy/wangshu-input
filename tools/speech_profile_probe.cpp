// Developer-only Windows x64 and x86 paired file replay. No microphone, TSF or network.
// Build from the source root with MinGW: g++ -std=c++17 -O2 -static -s -municode
// tools/speech_profile_probe.cpp -lbcrypt -lpsapi -o speech_profile_probe.exe
// Usage: speech_profile_probe <production|xasr-dev> FLOW RUNTIME_DIR
//        ENCODER DECODER JOINER TOKENS < public-pcm.bin
// FLOW: android-file, windows-file, android-stream, guarded (Windows stream),
// or raw (unguarded 100 ms reference). One pre-approved fixture per invocation.
// Little endian input: "WS16", uint32 1, uint32 frame count, signed 16 kHz
// mono PCM16 samples. Reject other samples before loading either runtime.
// See tests/voice_profile_probe_test.py for a WAV adapter and failure cases.
// Output is tab-separated. Text columns are lossless hex UTF-8, even for tabs.
// No answer keys, environment switches, fallback profiles or implicit imports.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <bcrypt.h>
#include <psapi.h>
#include <fcntl.h>
#include <io.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>
#include "../core/voice_tone.h"
#include "../windows/voice_format.h"
#include "../third_party/sherpa/c-api.h"

namespace {
using Clock = std::chrono::steady_clock;
using Path = std::filesystem::path;
constexpr int rate = wangshu::voice::SampleRate;
constexpr int block = rate / 10;

// Pin a single CPU runtime pair per binary. Neither the CLI nor the host OS
// selects the DLL architecture. These pins are for offline replay only.
#if defined(__x86_64__) || defined(_M_X64)
static_assert(sizeof(void*) == 8);
constexpr char architecture[] = "x64";
constexpr char sherpaHash[] = "614878147c05121aeb1514ec4fb3e48b89751591532eca9208235b9ab868306a";
constexpr char ortHash[] = "daa77083a45bf525da0dde9e87f85d8eb146f58f9c9aa7124ca84545e1c0f148";
#elif defined(__i386__) || defined(_M_IX86)
static_assert(sizeof(void*) == 4);
constexpr char architecture[] = "x86";
constexpr char sherpaHash[] = "873a8654e27109afb551a111970fb0cc20e1df41ac27bd9e20862b3e42d1bf14";
constexpr char ortHash[] = "97befda55eb61a09ed3d3ce4cac159041d8a715f878787c1811b0a8115d4b1d1";
#else
#error The speech replay probe has no verified runtime for this target.
#endif

struct Profile {
    const char* label;
    const char* type;
    int tail;
    std::array<const char*, 4> hashes;
};
constexpr Profile production{"production", "zipformer", 8000, {
    "8fa764187a261844f859d7143ebaa563af5d10adfece4c18a8f414c88cba2a9b",
    "2e3b5ec371f8899ee6acd829fd753ba45772df57a91bdf37cde3136354e7db7d",
    "1ed689c5ed19dbaa725d9d191bb4822b5f4855a39e1ffd28cbc1f340d25b2ee0",
    "a8e0e4ec53810e433789b54a5c0134a7eaa2ffca595a6334d54c00da858841d3"}};
// X-ASR 480 ms streaming zh-en punct INT8, sherpa-onnx export 2026-06-05.
// Development testing only. This program does not distribute model files.
constexpr Profile development{"xasr-dev", "zipformer2", 30720, {
    "908596dcc137a73b95be908ca55e88caa1b3dbbe8027c171615f4b0609c5eb1e",
    "a1cbc9eac2d5e3fb6617a218c67ad6daaa7f4e0fd225f08b2c22ab0413c8c257",
    "aedb7fa697b2ab43f20499826fff7c997eea7d67db77be97769aeeeb726e63b3",
    "b818a60878b9aae978cbb8ad594acbd403d76d1af2e31ef4197c84e2dbdba27c"}};

double ms(Clock::time_point start) {
    return std::chrono::duration<double, std::milli>(Clock::now() - start).count();
}
std::string hex(const std::string& text) {
    static const char alphabet[] = "0123456789abcdef";
    std::string result;
    result.reserve(2 * text.size());
    for (unsigned char byte : text) {
        result.push_back(alphabet[byte >> 4]);
        result.push_back(alphabet[byte & 15]);
    }
    return result;
}
template<class Feed> std::string sha256(Feed feed) {
    struct Hasher {
        BCRYPT_ALG_HANDLE alg = nullptr;
        BCRYPT_HASH_HANDLE hash = nullptr;
        ~Hasher() {
            if (hash) BCryptDestroyHash(hash);
            if (alg) BCryptCloseAlgorithmProvider(alg, 0);
        }
    } state;
    if (BCryptOpenAlgorithmProvider(&state.alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0 ||
        BCryptCreateHash(state.alg, &state.hash, nullptr, 0, nullptr, 0, 0) < 0)
        throw std::runtime_error("SHA-256 unavailable");
    feed([&](unsigned char* data, ULONG size) {
        if (BCryptHashData(state.hash, data, size, 0) < 0)
            throw std::runtime_error("SHA-256 update failed");
    });
    std::array<unsigned char, 32> digest{};
    if (BCryptFinishHash(state.hash, digest.data(), digest.size(), 0) < 0)
        throw std::runtime_error("SHA-256 unavailable");
    return hex(std::string(reinterpret_cast<char*>(digest.data()), digest.size()));
}

void verify(const Path& path, const char* expected) {
    if (!path.is_absolute() || !std::filesystem::is_regular_file(path))
        throw std::runtime_error("expected absolute file path");
    std::ifstream file(path, std::ios::binary);
    if (!file) throw std::runtime_error("file unreadable");
    const auto actual = sha256([&](auto update) {
        std::array<unsigned char, 65536> chunk{};
        while (file) {
            file.read(reinterpret_cast<char*>(chunk.data()), chunk.size());
            if (file.gcount()) update(chunk.data(), static_cast<ULONG>(file.gcount()));
        }
        if (file.bad() || !file.eof()) throw std::runtime_error("file read error");
    });
    if (actual != expected) throw std::runtime_error("profile SHA-256 mismatch");
}

std::string numberText(const std::string& raw) {
    if (raw.empty()) return {};
    if (raw.size() > 16384) throw std::runtime_error("unexpected result length");
    const int n = static_cast<int>(raw.size());
    std::wstring decoded(n, L'\0');
    const int wide = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, raw.data(), n, decoded.data(), n);
    if (!wide) throw std::runtime_error("invalid UTF-8 result");
    decoded.resize(wide);
    const auto formatted = wangshu::voice_format::numbers(decoded);
    if (formatted.empty()) return {};
    std::string bytes(4 * formatted.size(), '\0');
    const int len = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, formatted.data(),
        static_cast<int>(formatted.size()), bytes.data(), static_cast<int>(bytes.size()), nullptr, nullptr);
    if (!len) throw std::runtime_error("invalid UTF-16 result");
    bytes.resize(len);
    return bytes;
}

struct Runtime {
    HMODULE module = nullptr;
    ~Runtime() { if (module) FreeLibrary(module); }
#define WS_API(name) decltype(&SherpaOnnx##name) name = nullptr
    WS_API(GetVersionStr);
    WS_API(CreateOnlineRecognizer);
    WS_API(DestroyOnlineRecognizer);
    WS_API(CreateOnlineStream);
    WS_API(DestroyOnlineStream);
    WS_API(OnlineStreamAcceptWaveform);
    WS_API(OnlineStreamInputFinished);
    WS_API(IsOnlineStreamReady);
    WS_API(DecodeOnlineStream);
    WS_API(GetOnlineStreamResult);
    WS_API(DestroyOnlineRecognizerResult);
#undef WS_API
    template<class T> void resolve(T& destination, const char* symbol) {
        auto found = GetProcAddress(module, symbol);
        if (!found) throw std::runtime_error("missing runtime entry point");
        static_assert(sizeof(destination) == sizeof(found));
        std::memcpy(&destination, &found, sizeof(found));
    }
    void load(const Path& dir) {
        const auto sherpa = dir / L"sherpa-onnx-c-api.dll";
        const auto ort = dir / L"onnxruntime.dll";
        verify(sherpa, sherpaHash);
        verify(ort, ortHash);
        module = LoadLibraryExW(sherpa.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!module) throw std::runtime_error("cannot load local runtime");
        for (const auto& path : {sherpa, ort}) {
            const auto handle = GetModuleHandleW(path.filename().c_str());
            wchar_t actual[4096]{};
            const auto size = handle ? GetModuleFileNameW(handle, actual, 4096) : 0;
            if (!size || size >= 4096 || !std::filesystem::equivalent(path, actual))
                throw std::runtime_error("loaded runtime path mismatch");
        }
#define WS_RESOLVE(name) resolve(name, "SherpaOnnx" #name)
        WS_RESOLVE(GetVersionStr);
        WS_RESOLVE(CreateOnlineRecognizer);
        WS_RESOLVE(DestroyOnlineRecognizer);
        WS_RESOLVE(CreateOnlineStream);
        WS_RESOLVE(DestroyOnlineStream);
        WS_RESOLVE(OnlineStreamAcceptWaveform);
        WS_RESOLVE(OnlineStreamInputFinished);
        WS_RESOLVE(IsOnlineStreamReady);
        WS_RESOLVE(DecodeOnlineStream);
        WS_RESOLVE(GetOnlineStreamResult);
        WS_RESOLVE(DestroyOnlineRecognizerResult);
#undef WS_RESOLVE
        const char* version = GetVersionStr();
        if (!version || std::string(version) != "1.13.4")
            throw std::runtime_error("Sherpa-ONNX 1.13.4 required");
    }
};

void exact(void* dst, size_t bytes) {
    if (!std::cin.read(static_cast<char*>(dst), static_cast<std::streamsize>(bytes)))
        throw std::runtime_error("truncated PCM input");
}
int count(int maximum) {
    std::uint32_t value = 0;
    exact(&value, sizeof(value));
    if (!value || value > static_cast<std::uint32_t>(maximum))
        throw std::runtime_error("out-of-range PCM count");
    return static_cast<int>(value);
}

// Match the shared guard's accepted interval and stream restarts. Observe after
// each 100 ms of original PCM. This is a probe cadence, not the UI's paint clock.
void replay(const Runtime& api, const SherpaOnnxOnlineRecognizer* model, const Profile& profile,
            const std::string& flow, const std::vector<float>& pcm) {
    const bool guarded = flow == "guarded" || flow == "android-stream";
    const bool android = flow == "android-file" || flow == "android-stream";
    const bool file = flow == "windows-file" || flow == "android-file";
    const auto start = Clock::now();
    using Stream = std::unique_ptr<const SherpaOnnxOnlineStream, decltype(api.DestroyOnlineStream)>;
    Stream stream(api.CreateOnlineStream(model), api.DestroyOnlineStream);
    if (!stream) throw std::runtime_error("stream unavailable");
    wangshu::voice::ToneGuard guard;
    int through = 0, restarts = 0;
    auto restart = [&](int from) {
        stream.reset(api.CreateOnlineStream(model));
        if (!stream) throw std::runtime_error("stream restart failed");
        through = from;
        ++restarts;
    };
    int phase = 0;
    std::array<int, 3> steps{}; // Before padding, between padding and finish, after finish.
    auto drain = [&] {
        while (api.IsOnlineStreamReady(model, stream.get())) {
            api.DecodeOnlineStream(model, stream.get());
            ++steps[phase];
        }
    };
    auto feed = [&](int end) {
        while (through < end) {
            int n = std::min(block, end - through);
            api.OnlineStreamAcceptWaveform(stream.get(), rate, pcm.data() + through, n);
            through += n;
            drain();
        }
    };
    auto text = [&] {
        std::unique_ptr<const SherpaOnnxOnlineRecognizerResult, decltype(api.DestroyOnlineRecognizerResult)>
            result(api.GetOnlineStreamResult(model, stream.get()), api.DestroyOnlineRecognizerResult);
        if (!result || !result->text) throw std::runtime_error("snapshot unavailable");
        return std::string(result->text);
    };
    const int frames = static_cast<int>(pcm.size());
    int first = -1, revisions = 0, hidden = 0;
    double firstMs = -1;
    std::string firstText, previous;
    if (file) {
        api.OnlineStreamAcceptWaveform(stream.get(), rate, pcm.data(), frames);
        through = frames;
        // OfflineVoice.transcribe defers all decoding until after finish.
        // The Windows helper drains immediately from Asr::accept.
        if (!android) drain();
    }
    for (int offset = 0; !file && offset < frames; offset += block) {
        const auto n = std::min(block, frames - offset);
        if (guarded) {
            const auto from = guard.speechStart();
            guard.accept(pcm.data() + offset, n);
            if (from != guard.speechStart()) restart(guard.speechStart());
        }
        feed(guarded ? guard.decodableEnd() : offset + n);
        const bool mask = guarded && guard.previewBlocked();
        if (mask) ++hidden;
        auto shown = mask ? std::string{} : text();
        if (first < 0 && !shown.empty()) {
            first = offset + n;
            firstText = shown;
            firstMs = ms(start);
        }
        if (shown != previous) {
            ++revisions;
            previous = std::move(shown);
        }
    }
    const auto release = Clock::now();
    const int from = guarded ? guard.speechStart() : 0;
    const int end = guarded ? guard.speechEnd() : frames;
    const bool veto = guarded && (guard.blocked() || end <= from || (android && end - from < block));
    std::string finalText;
    if (!veto) {
        if (end < through) restart(from);
        feed(end);
        std::vector<float> tail(profile.tail);
        phase = 1;
        api.OnlineStreamAcceptWaveform(stream.get(), rate, tail.data(), profile.tail);
        if (!android) drain();
        phase = 2;
        api.OnlineStreamInputFinished(stream.get());
        drain();
        finalText = text();
    }
    const auto endMs = ms(release);
    const auto totalMs = ms(start);
    std::cout << "ROW\t0\t" << frames << '\t' << from << '\t' << end
              << '\t' << veto << '\t' << restarts << '\t' << hidden << '\t' << revisions
              << '\t' << first << '\t' << firstMs << '\t' << endMs << '\t' << totalMs
              << '\t' << hex(firstText) << '\t' << hex(previous) << '\t' << hex(finalText)
              << '\t' << hex(numberText(finalText)) << '\t' << steps[0] << '\t' << steps[1]
              << '\t' << steps[2] << '\t' << (veto ? 0 : profile.tail) << '\n';
}
} // namespace

int wmain(int argc, wchar_t** argv) {
    try {
        if (argc != 8) throw std::runtime_error("expected profile, flow, DLL directory and four model files");
        const std::wstring option(argv[1]), flow(argv[2]);
        if (option != L"production" && option != L"xasr-dev")
            throw std::runtime_error("unknown profile");
        if (flow != L"guarded" && flow != L"raw" && flow != L"android-stream" &&
            flow != L"android-file" && flow != L"windows-file")
            throw std::runtime_error("unknown flow");
        const std::string mode(flow.begin(), flow.end());
        const Profile& profile = option == L"production" ? production : development;
        if (_setmode(_fileno(stdin), _O_BINARY) < 0) throw std::runtime_error("binary stdin unavailable");
        char magic[4]{};
        exact(magic, sizeof(magic));
        if (std::memcmp(magic, "WS16", 4)) throw std::runtime_error("incorrect PCM format");
        count(1);
        const int n = count(wangshu::voice::MaxCaptureSamples);
        std::vector<std::int16_t> samples(n);
        exact(samples.data(), samples.size() * sizeof(samples[0]));
        if (std::cin.peek() != EOF || std::cin.bad()) throw std::runtime_error("unexpected PCM trailer");
        const auto digest = sha256([&](auto update) {
            update(reinterpret_cast<unsigned char*>(samples.data()), static_cast<ULONG>(2 * n));
        });
        constexpr const char* approved[]{
            "2cd864d270767bbae9142c8199a5024f4ad934ece7bb01cb9a7bf6fc834cdd31",
            "250ad0cb6db118eae8fb8c17f9a1ec29e4b4c86dae5502729626a55ff57fccf1",
            "eac8e3e75290c922ee389fdcc525ebb842bd47537ddd5b4e637e9d27fd585da6",
            "0c92bddb4e96f3ea9ec9f0f64a668255a6c15527ac09f6f119cafde60c7c4a39",
            "8dbf191f6bbad172ee28fbb1828a87d51a2f563330e1791907b8f3a30e3ecadf",
            "a1524e94b68f8320587eec2389bdb9e01347d312b3b5906e8f071e9b93b6c245"};
        if (std::find(std::begin(approved), std::end(approved), digest) == std::end(approved))
            throw std::runtime_error("unapproved PCM");
        std::array<std::string, 4> files;
        for (size_t i = 0; i < files.size(); ++i) {
            const Path path(argv[4+i]);
            verify(path, profile.hashes[i]);
            files[i] = path.u8string();
        }
        Runtime api;
        api.load(argv[3]);
        SherpaOnnxOnlineRecognizerConfig config{};
        config.feat_config.sample_rate = rate;
        config.feat_config.feature_dim = 80;
        config.model_config.transducer.encoder = files[0].c_str();
        config.model_config.transducer.decoder = files[1].c_str();
        config.model_config.transducer.joiner = files[2].c_str();
        config.model_config.tokens = files[3].c_str();
        config.model_config.model_type = profile.type;
        config.model_config.provider = "cpu";
        config.model_config.num_threads = 2;
        config.decoding_method = "modified_beam_search";
        config.max_active_paths = 4;
        const auto start = Clock::now();
        std::unique_ptr<const SherpaOnnxOnlineRecognizer, decltype(api.DestroyOnlineRecognizer)>
            model(api.CreateOnlineRecognizer(&config), api.DestroyOnlineRecognizer);
        if (!model) throw std::runtime_error("recognizer unavailable");
        std::cout << std::fixed << std::setprecision(3) << "LOAD3\t" << profile.label << '\t'
                  << mode << '\t' << profile.type << '\t' << profile.tail << '\t'
                  << api.GetVersionStr() << '\t' << ms(start) << '\t' << digest
                  << '\t' << architecture << '\n';
        std::vector<float> pcm(n);
        for (int j = 0; j < n; ++j) pcm[j] = samples[j] / 32768.f;
        replay(api, model.get(), profile, mode, pcm);
        PROCESS_MEMORY_COUNTERS memory{};
        if (!GetProcessMemoryInfo(GetCurrentProcess(), &memory, sizeof(memory)))
            throw std::runtime_error("peak memory unavailable");
        std::cout << "PEAK\t" << memory.PeakWorkingSetSize << '\n' << std::flush;
        if (!std::cout) throw std::runtime_error("receipt write failed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "ERROR " << error.what() << '\n';
        return 1;
    }
}
