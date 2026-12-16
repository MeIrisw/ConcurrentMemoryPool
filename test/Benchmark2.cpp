#include "ConcurrentAlloc.h"
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <thread>

// ntimes 一轮申请和释放内存的次数
// rounds 轮次
void BenchmarkMalloc(size_t ntimes, size_t nworks, size_t rounds)
{
	std::vector<std::thread> vthread(nworks);
	std::atomic<size_t> malloc_costtime(0); // 单位：微秒 (us)
	std::atomic<size_t> free_costtime(0);   // 单位：微秒 (us)

	for (size_t k = 0; k < nworks; ++k)
	{
		vthread[k] = std::thread([&]() {
			std::vector<void*> v;
			v.reserve(ntimes);

			for (size_t j = 0; j < rounds; ++j)
			{
				auto begin1 = std::chrono::steady_clock::now();
				for (size_t i = 0; i < ntimes; i++)
				{
					v.push_back(malloc(16));
					//v.push_back(malloc((16 + i) % 8192 + 1));
				}
				auto end1 = std::chrono::steady_clock::now();

				auto begin2 = std::chrono::steady_clock::now();
				for (size_t i = 0; i < ntimes; i++)
				{
					free(v[i]);
				}
				auto end2 = std::chrono::steady_clock::now();
				v.clear();

				malloc_costtime += static_cast<size_t>(
					std::chrono::duration_cast<std::chrono::microseconds>(end1 - begin1).count());
				free_costtime += static_cast<size_t>(
					std::chrono::duration_cast<std::chrono::microseconds>(end2 - begin2).count());
			}
			});
	}

	for (auto& t : vthread)
	{
		t.join();
	}

	printf("%zu个线程并发执行%zu轮次，每轮次malloc %zu次: 花费：%.2f ms\n",
		nworks, rounds, ntimes, malloc_costtime.load() / 1000.0);

	printf("%zu个线程并发执行%zu轮次，每轮次free %zu次: 花费：%.2f ms\n",
		nworks, rounds, ntimes, free_costtime.load() / 1000.0);

	printf("%zu个线程并发malloc&free %zu次，总计花费：%.2f ms\n",
		nworks, nworks * rounds * ntimes, (malloc_costtime.load() + free_costtime.load()) / 1000.0);
}


// 单轮次申请释放次数 线程数 轮次
void BenchmarkConcurrentMalloc(size_t ntimes, size_t nworks, size_t rounds)
{
	std::vector<std::thread> vthread(nworks);
	std::atomic<size_t> malloc_costtime(0); // 单位：微秒 (us)
	std::atomic<size_t> free_costtime(0);   // 单位：微秒 (us)

	for (size_t k = 0; k < nworks; ++k)
	{
		vthread[k] = std::thread([&]() {
			std::vector<void*> v;
			v.reserve(ntimes);

			for (size_t j = 0; j < rounds; ++j)
			{
				auto begin1 = std::chrono::steady_clock::now();
				for (size_t i = 0; i < ntimes; i++)
				{
					v.push_back(ConcurrentAlloc(16));
					//v.push_back(ConcurrentAlloc((16 + i) % 8192 + 1));
				}
				auto end1 = std::chrono::steady_clock::now();

				auto begin2 = std::chrono::steady_clock::now();
				for (size_t i = 0; i < ntimes; i++)
				{
					ConcurrentFree(v[i]);
				}
				auto end2 = std::chrono::steady_clock::now();
				v.clear();

				malloc_costtime += static_cast<size_t>(
					std::chrono::duration_cast<std::chrono::microseconds>(end1 - begin1).count());
				free_costtime += static_cast<size_t>(
					std::chrono::duration_cast<std::chrono::microseconds>(end2 - begin2).count());
			}
			});
	}

	for (auto& t : vthread)
	{
		t.join();
	}

	printf("%zu个线程并发执行%zu轮次，每轮次concurrent alloc %zu次: 花费：%.2f ms\n",
		nworks, rounds, ntimes, malloc_costtime.load() / 1000.0);

	printf("%zu个线程并发执行%zu轮次，每轮次concurrent dealloc %zu次: 花费：%.2f ms\n",
		nworks, rounds, ntimes, free_costtime.load() / 1000.0);

	printf("%zu个线程并发concurrent alloc&dealloc %zu次，总计花费：%.2f ms\n",
		nworks, nworks * rounds * ntimes, (malloc_costtime.load() + free_costtime.load()) / 1000.0);
}

int main()
{
	size_t n = 10000;
	std::cout << "==========================================================" << std::endl;
	BenchmarkConcurrentMalloc(n, 4, 10);
	std::cout << std::endl << std::endl;

	BenchmarkMalloc(n, 4, 10);
	std::cout << "==========================================================" << std::endl;

	return 0;
}