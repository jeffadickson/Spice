// Optional HeapForge evaluation. Compile standalone with the candidate include directory.
// One warmup then five alternating trials. Time bucket and insertion ordinal form a
// unique key. This measures push and drain only, without update or cancellation.
#include <heapforge/static_indexed_heap.hpp>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <queue>
#include <vector>

using Key = std::uint64_t;
using Indexed = heapforge::static_indexed_heap<unsigned, Key, 4096, 4, true>;

int main() {
    static heapforge::ownership_domain domain;
    static Indexed heap(domain);
    for (int round = 0; round < 6; ++round) {
        for (int j = 0; j < 2; ++j) {
            const bool indexed = (j + round) % 2 == 0;
            std::priority_queue<Key, std::vector<Key>, std::greater<Key>> queue;
            const auto start = std::chrono::steady_clock::now();
            Key hash = 1;
            for (unsigned batch = 0; batch < 100; ++batch) {
                for (unsigned i = 0; i < 4096; ++i) {
                    const Key key = (Key((i * 7919 + batch) % 256) << 32) | i;
                    if (indexed) {
                        Indexed::handle_type handle;
                        if (heap.try_push(i, key, handle) != heapforge::status::ok) return 1;
                    } else {
                        queue.push(key);
                    }
                }
                for (unsigned i = 0; i < 4096; ++i) {
                    Key key = 0;
                    unsigned id = 0;
                    if (indexed) {
                        if (heap.try_pop(id, key) != heapforge::status::ok || id != unsigned(key)) return 2;
                    } else {
                        key = queue.top();
                        queue.pop();
                    }
                    hash = hash * 31 + key;
                }
            }
            const double ms = std::chrono::duration<double, std::milli>(
                std::chrono::steady_clock::now() - start).count();
            if (hash != 1325462707664977921ULL) return 3;
            std::printf("%d %s %.3f %llu\n", round, indexed ? "indexed" : "std", ms,
                        static_cast<unsigned long long>(hash));
        }
    }
}
