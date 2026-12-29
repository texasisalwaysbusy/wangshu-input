#pragma once
#include <windows.h>
#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <utility>
#include "../core/engine.h"

namespace wangshu {

// The worker receives immutable inputs and an optional data-free wakeup.
// TSF objects and all candidate validation stay on the apartment thread.
class PredictionTask {
public:
    class Cancellation {
    public:
        using Stop = void (*)(void*);

        bool cancelled() const { return cancelled_.load(std::memory_order_acquire); }

        bool attach(void* context, Stop stop) {
            std::lock_guard lock(mutex_);
            if (cancelled() || stop_) return false;
            context_ = context;
            stop_ = stop;
            return true;
        }

        void detach() {
            std::lock_guard lock(mutex_);
            stop_ = nullptr;
            context_ = nullptr;
        }

    private:
        friend class PredictionTask;

        void cancel() {
            std::lock_guard lock(mutex_);
            if (cancelled_.exchange(true, std::memory_order_acq_rel)) return;
            if (stop_) stop_(context_);
        }

        std::atomic<bool> cancelled_{false};
        std::mutex mutex_;
        void* context_ = nullptr;
        Stop stop_ = nullptr;
    };

    using Enhance = std::function<std::vector<Candidate>(const std::vector<Candidate>&,
        const std::string&,const std::string&,Cancellation&)>;

    // Preparation owns the bundled model only. It has no text or TSF arguments.
    using Prepare = std::function<void()>;
    struct Provider {
        Enhance enhance;
        Prepare prepare;
    };

private:
    using Query = std::function<std::vector<Candidate>(Cancellation&)>;
    struct Payload {
        std::shared_ptr<PredictionTask> task;
        Query query;
        std::function<void()> notify;
        HMODULE module=nullptr;
    };

    static VOID CALLBACK calculate(PTP_CALLBACK_INSTANCE instance, PVOID opaque) noexcept {
        std::unique_ptr<Payload> input(static_cast<Payload*>(opaque));
        if (input->module) FreeLibraryWhenCallbackReturns(instance, input->module);
        auto result = input->task;
        try {
            if (!result->cancellation_.cancelled())
                result->candidates_ = input->query(result->cancellation_);
        } catch (...) {
            // A failed optional query leaves ordinary input available.
        }
        auto notify = std::move(input->notify);
        input.reset();
        result->ready_.store(true, std::memory_order_release);
        if (notify && !result->cancellation_.cancelled()) {
            try { notify(); } catch (...) { /* Timer polling remains available. */ }
        }
    }

    std::atomic<bool> ready_{false};
    Cancellation cancellation_;
    std::vector<Candidate> candidates_;

    static std::shared_ptr<PredictionTask> schedule(Query query, std::function<void()> notify = {}) {
        auto task = std::make_shared<PredictionTask>();
        auto input = std::make_unique<Payload>(Payload{task,std::move(query),std::move(notify),nullptr});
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
            std::string before, std::string after, bool english, bool numericPanel = false,
            std::function<void()> notify = {}) {
        if (!engine || before.empty() || before.size() > 1024 || after.size() > 1024) return {};
        return schedule([engine=std::move(engine),before=std::move(before),after=std::move(after),english,numericPanel](Cancellation&) {
            return engine->predictForDisplay(before,after,english,numericPanel);
        }, std::move(notify));
    }

    static std::shared_ptr<PredictionTask> prepare(Prepare load) {
        if (!load) return {};
        return schedule([load=std::move(load)](Cancellation&) {
            load();
            return std::vector<Candidate>{};
        });
    }

    static std::shared_ptr<PredictionTask> enhance(Enhance provider,std::vector<Candidate> base,
            std::string before,std::string after, std::function<void()> notify = {}) {
        if (!provider || base.empty() || base.size()>8 || before.empty() ||
                before.size()>1024 || after.size()>1024) return {};
        return schedule([provider=std::move(provider),base=std::move(base),
                         before=std::move(before),after=std::move(after)](Cancellation& cancellation) {
            return provider(base,before,after,cancellation);
        }, std::move(notify));
    }

    bool ready() const { return ready_.load(std::memory_order_acquire); }
    // Keep the slot occupied until the callback exits, even after cancellation.
    void cancel() { cancellation_.cancel(); }
    std::vector<Candidate> take() {
        if (!ready() || cancellation_.cancelled()) return {};
        return std::move(candidates_);
    }
};

}
