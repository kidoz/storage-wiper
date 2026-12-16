#include "viewmodels/ViewModelTasks.hpp"

#include <exception>
#include <utility>

void ViewModelTasks::PoolDeleter::operator()(GThreadPool* pool) const noexcept {
    g_thread_pool_free(pool, FALSE, FALSE);
}

auto ViewModelTasks::make_pool(int workers) -> Pool {
    return Pool{g_thread_pool_new(
        [](gpointer data, gpointer) noexcept {
            const std::unique_ptr<Task> task{static_cast<Task*>(data)};
            try {
                (*task)();
            } catch (const std::exception& error) {
                g_warning("ViewModel task failed: %s", error.what());
            } catch (...) {
                g_warning("ViewModel task failed with an unknown exception");
            }
        },
        nullptr, workers, FALSE, nullptr)};
}

void ViewModelTasks::submit(GThreadPool* pool, Task task) {
    // GLib queues the task even if creating an additional worker fails.
    GError* error = nullptr;
    if (!g_thread_pool_push(pool, new Task(std::move(task)), &error)) {
        g_warning("Could not start ViewModel worker: %s", error->message);
        g_error_free(error);
    }
}

void ViewModelTasks::request(Task task) {
    const auto stopped = token();
    if (stopped.stop_requested())
        return;
    submit(requests_.get(), [stopped, task = std::move(task)] {
        if (!stopped.stop_requested())
            task();
    });
}

void ViewModelTasks::control(Task task) {
    submit(controls_.get(), std::move(task));
}
