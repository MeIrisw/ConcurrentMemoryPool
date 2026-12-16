#include "ConcurrentAlloc.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdlib>
#include <iomanip>
#include <iostream>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace {

using SteadyClock = std::chrono::steady_clock;

// 防止编译器在 -O2/-O3 下把“分配后未使用的指针”直接优化掉（零指令开销）
inline void DoNotOptimize(void* ptr)
{
#if defined(__GNUC__) || defined(__clang__)
    asm volatile("" : "+r"(ptr) : : "memory");
#else
    volatile void* sink = ptr;
    (void)sink;
#endif
}

// 线程起跑同步门：保证所有工作线程同时开始竞争，避免先启动的线程先跑完
class StartGate
{
public:
    explicit StartGate(size_t threadCount)
        : _target(threadCount)
    {}

    void ArriveAndWait()
    {
        std::unique_lock<std::mutex> lock(_mtx);
        if (++_arrived == _target)
        {
            _cvAllReady.notify_one();
        }
        _cvGo.wait(lock, [this]() { return _go; });
    }

    void WaitAllReadyAndRelease()
    {
        std::unique_lock<std::mutex> lock(_mtx);
        _cvAllReady.wait(lock, [this]() { return _arrived == _target; });
        _go = true;
        _cvGo.notify_all();
    }

private:
    size_t _target = 0;
    size_t _arrived = 0;
    bool _go = false;
    std::mutex _mtx;
    std::condition_variable _cvAllReady;
    std::condition_variable _cvGo;
};

struct BenchResult
{
    double allocMs = 0.0;   // 所有线程累计分配耗时 (ms)
    double freeMs = 0.0;    // 所有线程累计释放耗时 (ms)
    double wallMs = 0.0;    // 端到端真实墙钟耗时 (ms)
    size_t totalOps = 0;    // 总分配次数（总释放次数相同）

    double TotalThreadMs() const { return allocMs + freeMs; }

    // 每秒完成的“分配+释放”对数（单位：百万次/秒，M pairs/s）
    double ThroughputMPairsPerSec() const
    {
        if (wallMs <= 0.0)
            return 0.0;
        return (static_cast<double>(totalOps) / (wallMs / 1000.0)) / 1e6;
    }
};

template <typename AllocFn, typename FreeFn, typename SizeFn>
BenchResult RunBenchmark(size_t ntimes,
                         size_t nworks,
                         size_t rounds,
                         AllocFn allocFn,
                         FreeFn freeFn,
                         SizeFn sizeFn)
{
    std::vector<std::thread> threads;
    threads.reserve(nworks);

    std::atomic<uint64_t> allocNs(0);
    std::atomic<uint64_t> freeNs(0);
    StartGate gate(nworks);

    for (size_t k = 0; k < nworks; ++k)
    {
        threads.emplace_back([&, k]() {
            std::vector<void*> ptrs;
            ptrs.reserve(ntimes); // 提前预留，避免 vector 扩容本身干扰计时

            gate.ArriveAndWait();

            for (size_t r = 0; r < rounds; ++r)
            {
                const auto allocBegin = SteadyClock::now();
                for (size_t i = 0; i < ntimes; ++i)
                {
                    const size_t sz = sizeFn(k, r, i);
                    void* p = allocFn(sz);
                    DoNotOptimize(p);
                    ptrs.push_back(p);
                }
                const auto allocEnd = SteadyClock::now();

                const auto freeBegin = SteadyClock::now();
                for (size_t i = 0; i < ntimes; ++i)
                {
                    freeFn(ptrs[i]);
                }
                const auto freeEnd = SteadyClock::now();

                ptrs.clear();

                allocNs.fetch_add(
                    static_cast<uint64_t>(
                        std::chrono::duration_cast<std::chrono::nanoseconds>(allocEnd - allocBegin).count()),
                    std::memory_order_relaxed);
                freeNs.fetch_add(
                    static_cast<uint64_t>(
                        std::chrono::duration_cast<std::chrono::nanoseconds>(freeEnd - freeBegin).count()),
                    std::memory_order_relaxed);
            }
        });
    }

    gate.WaitAllReadyAndRelease();
    const auto wallBegin = SteadyClock::now();
    for (auto& t : threads)
    {
        t.join();
    }
    const auto wallEnd = SteadyClock::now();

    BenchResult res;
    res.allocMs = static_cast<double>(allocNs.load()) / 1e6;
    res.freeMs = static_cast<double>(freeNs.load()) / 1e6;
    res.wallMs = static_cast<double>(
                     std::chrono::duration_cast<std::chrono::nanoseconds>(wallEnd - wallBegin).count()) /
                 1e6;
    res.totalOps = nworks * rounds * ntimes;
    return res;
}

void PrintRow(const std::string& label, const BenchResult& r)
{
    std::cout << "  " << std::left << std::setw(18) << label
              << std::right << std::fixed << std::setprecision(2)
              << std::setw(10) << r.allocMs << " ms"
              << std::setw(10) << r.freeMs << " ms"
              << std::setw(10) << r.TotalThreadMs() << " ms"
              << std::setw(10) << r.wallMs << " ms"
              << std::setw(10) << r.ThroughputMPairsPerSec() << " M/s\n";
}

template <typename SizeFn>
void RunCompareSuite(const std::string& title,
                     size_t ntimes,
                     size_t nworks,
                     size_t rounds,
                     SizeFn sizeFn)
{
    std::cout << "\n[" << title << "] "
              << "threads=" << nworks << ", rounds=" << rounds
              << ", ntimes=" << ntimes
              << ", total=" << (nworks * rounds * ntimes) << " alloc+free pairs\n";
    std::cout << "  " << std::left << std::setw(18) << "Allocator"
              << std::right
              << std::setw(13) << "Alloc(sum)"
              << std::setw(13) << "Free(sum)"
              << std::setw(13) << "Total(sum)"
              << std::setw(13) << "Wall"
              << std::setw(14) << "Throughput\n";
    std::cout << "  " << std::string(81, '-') << "\n";

    auto mallocRes = RunBenchmark(
        ntimes, nworks, rounds,
        [](size_t sz) { return std::malloc(sz); },
        [](void* p) { std::free(p); },
        sizeFn);

    auto poolRes = RunBenchmark(
        ntimes, nworks, rounds,
        [](size_t sz) { return ConcurrentAlloc(sz); },
        [](void* p) { ConcurrentFree(p); },
        sizeFn);

    PrintRow("malloc/free", mallocRes);
    PrintRow("ConcurrentAlloc", poolRes);

    if (poolRes.TotalThreadMs() > 0.0 && poolRes.wallMs > 0.0)
    {
        std::cout << std::fixed << std::setprecision(2)
                  << "  => Speedup (ConcurrentAlloc vs malloc): "
                  << (mallocRes.TotalThreadMs() / poolRes.TotalThreadMs()) << "x (thread sum), "
                  << (mallocRes.wallMs / poolRes.wallMs) << "x (wall clock)\n";
    }
}

size_t ParsePositiveArg(const char* arg, size_t fallback)
{
    if (arg == nullptr)
        return fallback;
    char* end = nullptr;
    unsigned long long val = std::strtoull(arg, &end, 10);
    if (end == arg || *end != '\0' || val == 0)
        return fallback;
    return static_cast<size_t>(val);
}

} // namespace

int main(int argc, char* argv[])
{
    // 用法: ./Benchmark [ntimes] [nworks] [rounds]
    const size_t ntimes = (argc > 1) ? ParsePositiveArg(argv[1], 10000) : 10000;
    const size_t nworks = (argc > 2) ? ParsePositiveArg(argv[2], 4) : 4;
    const size_t rounds = (argc > 3) ? ParsePositiveArg(argv[3], 10) : 10;

    std::cout << "===================================================================================\n";
    std::cout << " ConcurrentMemoryPool Benchmark (std::chrono::steady_clock)\n";
    std::cout << " Usage: " << argv[0] << " [ntimes=10000] [nworks=4] [rounds=10]\n";
#if !defined(__OPTIMIZE__)
    std::cout << " [WARNING] Compiled without optimization (-O0). Build with -DCMAKE_BUILD_TYPE=Release!\n";
#endif
    std::cout << "===================================================================================\n";

    // 场景 1：固定小块（16B）—— 主要考察 ThreadCache 命中热路径
    RunCompareSuite("Fixed Small (16B)", ntimes, nworks, rounds,
                    [](size_t /*tid*/, size_t /*round*/, size_t /*i*/) {
                        return static_cast<size_t>(16);
                    });

    // 场景 2：变化尺寸小块（1B ~ 8192B）—— 考察多桶分布、CentralCache 批量搬运与回收
    RunCompareSuite("Varied Small (1B ~ 8KB)", ntimes, nworks, rounds,
                    [](size_t /*tid*/, size_t /*round*/, size_t i) {
                        return (16 + i) % 8192 + 1;
                    });

    // 场景 3：中等尺寸混合（64B ~ 64KB）—— 考察多页 Span 切分与 PageCache 合并
    const size_t medNtimes = (ntimes >= 10) ? (ntimes / 10) : 1;
    RunCompareSuite("Varied Medium (64B ~ 64KB)", medNtimes, nworks, rounds,
                    [](size_t tid, size_t /*round*/, size_t i) {
                        return ((i * 1024 + tid * 256) % (64 * 1024)) + 64;
                    });

    std::cout << "\n===================================================================================\n";
    return 0;
}
