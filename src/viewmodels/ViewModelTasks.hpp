#pragma once

#include <glib.h>

#include <functional>
#include <memory>
#include <stop_token>

// GLib owns worker lifetimes. Pool destruction drains accepted work without
// waiting on the GTK thread, even when the last owner is itself a worker.
class ViewModelTasks {
public:
    using Task = std::function<void()>;

    ~ViewModelTasks() { stop_requests(); }

    void request(Task task);
    void control(Task task);
    void stop_requests() noexcept { stop_.request_stop(); }
    [[nodiscard]] auto token() const noexcept -> std::stop_token { return stop_.get_token(); }

private:
    struct PoolDeleter {
        void operator()(GThreadPool* pool) const noexcept;
    };
    using Pool = std::unique_ptr<GThreadPool, PoolDeleter>;
    static auto make_pool(int workers) -> Pool;
    static void submit(GThreadPool* pool, Task task);

    std::stop_source stop_;
    Pool requests_ = make_pool(4);
    // Keep cancellation and plan disposal independent of pending authorization.
    Pool controls_ = make_pool(2);
};
