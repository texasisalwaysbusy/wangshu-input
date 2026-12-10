#pragma once
#include <windows.h>
#include <atomic>
#include <functional>
#include <memory>
#include <utility>
#include "../core/engine.h"

namespace wangshu {

// Worker payload contains only the immutable engine and bounded text values.
// TSF objects and all candidate validation stay on the apartment thread.
class PredictionTask {
public:
    using Enhance = std::function<std::vector<Candidate>(const std::vector<Candidate>&,
        const std::string&,const std::string&)>;

private:
    struct Payload {
        std::shared_ptr<PredictionTask> task;
        std::function<std::vector<Candidate>()> query;
        HMODULE module=nullptr;
    };

    static VOID CALLBACK calculate(PTP_CALLBACK_INSTANCE instance, PVOID opaque) noexcept {
        std::unique_ptr<Payload> input(static_cast<Payload*>(opaque));
        if (input->module) FreeLibraryWhenCallbackReturns(instance, input->module);
        auto result = input->task;
        try {
            if (!result->cancelled_.load(std::memory_order_acquire))
                result->candidates_ = input->query();
        } catch (...) {
            // A failed optional query leaves ordinary input available.
        }
        input.reset();
        result->ready_.store(true, std::memory_order_release);
    }

    std::atomic<bool> ready_{false};
    std::atomic<bool> cancelled_{false};
    std::vector<Candidate> candidates_;

    static std::shared_ptr<PredictionTask> schedule(std::function<std::vector<Candidate>()> query) {
        auto task = std::make_shared<PredictionTask>();
        auto input = std::make_unique<Payload>(Payload{task,std::move(query),nullptr});
        HMODULE module = nullptr;
        if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,
                               reinterpret_cast<LPCWSTR>(&calculate), &module)) return {};
        if (module == GetModuleHandleW(nullptr)) FreeLibrary(module);
        else input->module = module;
        auto* payload = input.release();
        if (TrySubmitThreadpoolCallback(&calculate, payload, nullptr)) return task;
        if (payload->module) FreeLibrary(payload->module);
        delete payload;
        return {};
    }

public:
    static std::shared_ptr<PredictionTask> start(std::shared_ptr<const Engine> engine,
            std::string before, std::string after, bool english, bool numericPanel = false) {
        if (!engine || before.empty() || before.size() > 1024 || after.size() > 1024) return {};
        return schedule([engine=std::move(engine),before=std::move(before),after=std::move(after),english,numericPanel] {
            return engine->predictForDisplay(before,after,english,numericPanel);
        });
    }

    static std::shared_ptr<PredictionTask> enhance(Enhance provider,std::vector<Candidate> base,
            std::string before,std::string after) {
        if (!provider || base.empty() || base.size()>8 || before.empty() ||
                before.size()>1024 || after.size()>1024) return {};
        return schedule([provider=std::move(provider),base=std::move(base),
                         before=std::move(before),after=std::move(after)] {
            return provider(base,before,after);
        });
    }

    bool ready() const { return ready_.load(std::memory_order_acquire); }
    // Keep the slot occupied until the callback exits, even after cancellation.
    void cancel() { cancelled_.store(true, std::memory_order_release); }
    std::vector<Candidate> take() {
        if (!ready() || cancelled_.load(std::memory_order_acquire)) return {};
        return std::move(candidates_);
    }
};

}
