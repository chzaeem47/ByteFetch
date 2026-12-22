#pragma once

#include <algorithm>
#include <condition_variable>
#include <cstddef>
#include <deque>
#include <exception>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <vector>

namespace bytefetch {

template<class Task>
void parallelJobs(
    std::size_t count,
    std::size_t workers,
    Task task
) {

    if (!workers || workers > 8) {
        throw std::invalid_argument(
            "Use 1-8 workers"
        );
    }

    // Shared resources
    std::mutex lock;

    std::condition_variable ready;
    std::condition_variable space;

    std::deque<std::size_t> queue;

    bool done = false;

    std::exception_ptr failure;

    // Handle worker failures
    auto cancel = [&] {

        std::lock_guard guard(lock);

        if (!failure) {
            failure = std::current_exception();
        }

        ready.notify_all();
        space.notify_all();
    };

    // Consumer threads
    auto consume = [&] {

        try {

            while (true) {

                std::unique_lock guard(lock);

                ready.wait(guard, [&] {

                    return failure ||
                           done ||
                           !queue.empty();
                });

                if (failure || queue.empty()) {
                    return;
                }

                auto i = queue.front();

                queue.pop_front();

                guard.unlock();

                space.notify_one();

                // Execute the download task
                task(i);
            }

        } catch (...) {

            cancel();
        }
    };

    // Worker thread pool
    std::vector<std::jthread> threads;

    try {

        for (
            std::size_t w = 0;
            w < std::min(count, workers);
            ++w
        ) {

            threads.emplace_back(consume);
        }

        // Producer
        for (std::size_t i = 0; i < count; ++i) {

            std::unique_lock guard(lock);

            space.wait(guard, [&] {

                return failure ||
                       queue.size() < workers * 2;
            });

            if (failure) {
                break;
            }

            queue.push_back(i);

            guard.unlock();

            ready.notify_one();
        }

    } catch (...) {

        cancel();
    }

    {
        std::lock_guard guard(lock);
        done = true;
    }

    ready.notify_all();

    // Join worker threads
    threads.clear();

    if (failure) {

        std::rethrow_exception(failure);
    }
}

}
