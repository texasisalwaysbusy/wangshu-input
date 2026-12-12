// Exercise the production helper's waveform boundary with an in-process decoder double.
#define wmain voice_helper_entry
#include "voice_helper.cpp"
#undef wmain
#include <chrono>
#include <sstream>

namespace {
struct Observed {
    int rate = 0;
    int calls = 0;
    bool finished = false;
    bool correct = true;
} observed;

void accept(const SherpaOnnxOnlineStream*, int32_t rate, const float* samples, int32_t size) {
    ++observed.calls;
    if (rate != observed.rate || observed.finished) observed.correct = false;
    if (observed.calls == 2) {
        if (size != rate / 2) observed.correct = false;
        for (int32_t i = 0; i < size; ++i)
            if (samples[i] != 0.0f) observed.correct = false;
    }
}
int32_t ready(const SherpaOnnxOnlineRecognizer*, const SherpaOnnxOnlineStream*) { return 0; }
void finish(const SherpaOnnxOnlineStream*) { observed.finished = true; }
const SherpaOnnxOnlineRecognizerResult* result(
        const SherpaOnnxOnlineRecognizer*, const SherpaOnnxOnlineStream*) {
    static SherpaOnnxOnlineRecognizerResult value{};
    value.text = "synthetic";
    if (!observed.finished) observed.correct = false;
    return &value;
}
void destroy(const SherpaOnnxOnlineRecognizerResult*) {}

void cancelAtFinish(const SherpaOnnxOnlineStream* stream) {
    finish(stream);
    cancelled = true;
}

bool checkFinalCancellation() {
    Asr decoder;
    observed = {};
    observed.rate = 16000;
    decoder.pSherpaOnnxOnlineStreamAcceptWaveform = accept;
    decoder.pSherpaOnnxIsOnlineStreamReady = ready;
    decoder.pSherpaOnnxOnlineStreamInputFinished = cancelAtFinish;
    decoder.pSherpaOnnxGetOnlineStreamResult = result;
    decoder.pSherpaOnnxDestroyOnlineRecognizerResult = destroy;
    std::ostringstream output;
    const int status = publishFinalResult(decoder, true, 16000, output);
    cancelled = false;
    if (status != 3 || !observed.finished || !output.str().empty()) return false;

    decoder.pSherpaOnnxOnlineStreamInputFinished = finish;
    observed = {};
    observed.rate = 16000;
    finishRecording = true;
    const int normal = publishFinalResult(decoder, true, 16000, output);
    finishRecording = false;
    return normal == 0 && output.str() == "RESULT synthetic\n";
}

class PausedOutput : public std::stringbuf {
    std::mutex mutex;
    std::condition_variable changed;
    bool entered = false;
    bool released = false;
protected:
    std::streamsize xsputn(const char* data, std::streamsize size) override {
        std::unique_lock<std::mutex> lock(mutex);
        entered = true;
        changed.notify_one();
        changed.wait(lock, [this] { return released; });
        lock.unlock();
        return std::stringbuf::xsputn(data, size);
    }
public:
    bool waitForWrite() {
        std::unique_lock<std::mutex> lock(mutex);
        return changed.wait_for(lock, std::chrono::seconds(3), [this] { return entered; });
    }
    void resume() {
        {
            std::lock_guard<std::mutex> lock(mutex);
            released = true;
        }
        changed.notify_one();
    }
};

SherpaOnnxOnlineRecognizerResult previewValue{};
const SherpaOnnxOnlineRecognizerResult* previewResult(const SherpaOnnxOnlineRecognizer*,
                                                       const SherpaOnnxOnlineStream*) {
    return &previewValue;
}

bool checkFirstPreview() {
    Asr decoder;
    decoder.pSherpaOnnxGetOnlineStreamResult = previewResult;
    decoder.pSherpaOnnxDestroyOnlineRecognizerResult = destroy;
    for (int mode : {0, 1, 2, 3}) {
        std::ostringstream output;
        {
            PreviewReporter reporter(output);
            previewValue.text = "";
            for (int i=0; i<4; ++i) reporter.afterAudio(decoder,1600,16000);
            cancelled = mode == 1;
            finishRecording = mode == 2;
            previewValue.text = "early";
            reporter.afterAudio(decoder,1600,16000);
            if (mode == 3) {
                reporter.afterAudio(decoder,1600,16000);
                previewValue.text = "not due";
                reporter.afterAudio(decoder,1600,16000);
            }
        }
        cancelled = finishRecording = false;
        if (output.str() != ((mode == 0 || mode == 3) ? "PREVIEW early\n" : "")) return false;
    }
    return true;
}

bool checkProvisionalTonePreview() {
    Asr decoder;
    decoder.pSherpaOnnxGetOnlineStreamResult = previewResult;
    decoder.pSherpaOnnxDestroyOnlineRecognizerResult = destroy;
    decoder.capture = std::make_unique<CapturedSpeech>();
    auto& guard = decoder.capture->tone;
    previewValue.text = "temporary";
    // At the first 300 ms preview, only one complete tone block has arrived.
    std::array<float, 4800> samples{};
    for (int i = 3840; i < 4800; ++i)
        samples[i] = 0.25f * std::sin(2.0 * 3.141592653589793 * 3000 * i / 16000);
    guard.accept(samples.data(), 4800);
    if (!guard.previewBlocked() || guard.blocked()) return false;
    std::ostringstream output;
    {
        PreviewReporter reporter(output);
        reporter.afterAudio(decoder, 4800, 16000);
    }
    if (!output.str().empty() || !decoder.capturedPreview().empty()) return false;
    // Broadband input must release the provisional gate.
    unsigned seed = 42;
    for (auto& value : samples) {
        seed = seed * 1664525u + 1013904223u;
        value = static_cast<float>(seed >> 16) / 131072.f - 0.25f;
    }
    guard.accept(samples.data(), 4800);
    return !guard.previewBlocked() && decoder.capturedPreview() == "temporary";
}

enum class EndRequest { None, Finish, Cancel };

bool checkSlowPreviewOutput(EndRequest request) {
    Asr decoder;
    decoder.pSherpaOnnxGetOnlineStreamResult = previewResult;
    decoder.pSherpaOnnxDestroyOnlineRecognizerResult = destroy;
    PausedOutput target;
    std::ostream output(&target);
    bool waiting = false;
    {
        PreviewReporter reporter(output);
        previewValue.text = "first";
        reporter.afterAudio(decoder, 4000, 16000);
        waiting = target.waitForWrite();
        previewValue.text = "obsolete";
        reporter.afterAudio(decoder, 4000, 16000);
        previewValue.text = "latest";
        reporter.afterAudio(decoder, 4000, 16000);
        // The first line is already in flight. The second still belongs to the queue.
        if (request == EndRequest::Finish) finishRecording = true;
        if (request == EndRequest::Cancel) cancelled = true;
        target.resume();
    }
    finishRecording = cancelled = false;
    const auto expected = request == EndRequest::None ? "PREVIEW first\nPREVIEW latest\n"
                                                      : "PREVIEW first\n";
    return waiting && target.str() == expected;
}
}

int main() {
    if (!checkFinalCancellation()) {
        std::cerr << "FAIL cancellation during final decode or normal finish\n";
        return 1;
    }
    std::cout << "PASS cancellation during final decode suppresses output, finish preserves it\n";
    for (int rate : {8000, 16000}) {
        observed = {};
        observed.rate = rate;
        Asr decoder;
        decoder.pSherpaOnnxOnlineStreamAcceptWaveform = accept;
        decoder.pSherpaOnnxIsOnlineStreamReady = ready;
        decoder.pSherpaOnnxOnlineStreamInputFinished = finish;
        decoder.pSherpaOnnxGetOnlineStreamResult = result;
        decoder.pSherpaOnnxDestroyOnlineRecognizerResult = destroy;
        float sample = 0.125f;
        decoder.accept(&sample, 1, rate);
        if (decoder.result(rate) != "synthetic" || observed.calls != 2 || !observed.correct)
            return 1;
        std::cout << "PASS " << rate << " Hz input and half-second tail keep one sample rate\n";
    }
    if (!checkProvisionalTonePreview()) {
        std::cout << "FAIL provisional tone preview or release\n";
        return 1;
    }
    std::cout << "PASS provisional tone hides the first preview and broadband input releases it\n";
    if (!checkFirstPreview()) return 1;
    std::cout << "PASS early preview respects cadence, release and cancellation\n";
    if (!checkSlowPreviewOutput(EndRequest::None)) return 1;
    std::cout << "PASS blocked preview consumer does not block producer and only latest pending update is retained\n";
    const bool finishOk = checkSlowPreviewOutput(EndRequest::Finish);
    const bool cancelOk = checkSlowPreviewOutput(EndRequest::Cancel);
    std::cout << (finishOk ? "PASS" : "FAIL") << " finish discards queued preview\n";
    std::cout << (cancelOk ? "PASS" : "FAIL") << " cancel discards queued preview\n";
    return finishOk && cancelOk ? 0 : 1;
}
