#include "worker_pool.hpp"

#include <atomic>
#include <chrono>
#include <iostream>

int main() {

    using namespace std::chrono;

    for (unsigned n : {1u, 4u}) {

        std::atomic<int> hits[40]{};

        std::atomic<int> active{0};

        std::atomic<bool> overlap{false};

        auto start = steady_clock::now();

        bytefetch::parallelJobs(
            40,
            n,
            [&](std::size_t i) {

                if (++active > 1) {
                    overlap = true;
                }

                ++hits[i];

                std::this_thread::sleep_for(
                    milliseconds(10)
                );

                --active;
            }
        );

        for (auto& hit : hits) {

            if (hit != 1) {
                return 1;
            }
        }

        if (active != 0 ||
            overlap != (n > 1)) {

            return 2;
        }

        std::cout
            << n
            << " worker(s), 40 simulated jobs: "
            << duration_cast<milliseconds>(
                steady_clock::now() - start
            ).count()
            << " ms\n";
    }

    // Test error propagation
    try {

        bytefetch::parallelJobs(
            100,
            4,
            [](std::size_t i) {

                if (i == 2) {

                    throw std::runtime_error(
                        "simulated failure"
                    );
                }
            }
        );

    } catch (const std::runtime_error&) {

        std::cout
            << "Worker error reached caller\n";

        return 0;
    }

    return 3;
}
