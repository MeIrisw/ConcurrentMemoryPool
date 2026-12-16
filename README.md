# ConcurrentMemoryPool

一个仿照 Google [TCMalloc](https://github.com/google/tcmalloc) 设计实现的 C++11 高并发内存池，面向 **64 位 Linux** 环境（同时保留了 Windows 系统调用分支），采用三层缓存架构与三层基数树页映射，旨在解决多线程场景下的锁竞争与内存碎片问题。

---

## 核心特性

- **三层缓存架构**：`ThreadCache`（线程私有无锁缓存）+ `CentralCache`（中心细粒度桶锁缓存）+ `PageCache`（页级切分与前后合并缓存）。
- **分段对齐策略**：小对象（`<= 256 KB`）划分为 `208` 个自由链表桶，将内部碎片率整体控制在约 `10% ~ 11%`。
- **慢开始反馈调节与动态回收**：`ThreadCache` 按需批量向 `CentralCache` 拉取内存块，当单桶空闲块超过阈值时批量归还，避免单线程囤积内存。
- **页合并缓解外部碎片**：当 `Span` 内所有切分块归还（`use_count == 0`）后回收到 `PageCache`，自动向左、向右合并相邻空闲页（上限 `128` 页）。
- **脱离 `new`/`delete`**：使用定长对象内存池 `ObjectPool<T>` 管理 `ThreadCache` 与 `Span` 元数据，避免内存池内部反向依赖系统分配器。
- **免传大小的释放接口**：在 `Span::_objSize` 中记录块大小，`ConcurrentFree(void* ptr)` 无需传入对象尺寸，接口语义与标准 `free` 一致。
- **64 位三层基数树加速查找**：使用 `TCMalloc_PageMap3<51>` 替代 `std::unordered_map` 维护 `PageID -> Span*` 映射，释放路径查询无需持有 `PageCache` 全局锁。
- **Linux 8 KiB 页对齐适配**：针对 Linux 默认 `4 KiB` 系统页与内存池 `8 KiB` 页的差异，`SystemAlloc` 通过多映射并 `munmap` 首尾多余区域，确保地址严格按 `8 KiB` 对齐。

---

## 架构设计

### 整体分配与释放路径

```mermaid
flowchart TD
    App["用户线程: ConcurrentAlloc / ConcurrentFree"]

    App -->|"<= 256 KB"| TC["ThreadCache (TLS 无锁, 208 个自由链表桶)"]
    App -->|"256 KB < size <= 1 MB (128页)"| PC
    App -->|"> 1 MB (> 128页)"| OS

    TC <-->|"慢开始批量拉取 / 过长批量归还"| CC["CentralCache (全局单例, 208 个 SpanList, 细粒度桶锁)"]
    CC <-->|"块页匹配申请 Span / use_count==0 归还 Span"| PC["PageCache (全局单例, 1~128 页 SpanList, 整体锁 + 页合并)"]
    PC <-->|"128 页批量申请 / >128 页直接释放"| OS["操作系统: mmap / munmap (8 KiB 对齐)"]

    PM["TCMalloc_PageMap3 (64 位三层基数树: PageID -> Span*)"] -.->|"无锁查 Span (MapObjectToSpan)"| App
    PM -.->|"释放定位所属 Span"| CC
    PC -->|"Ensure / set 维护页映射"| PM
```

### 三层模块职责

| 层级 | 核心类 | 锁策略 | 主要职责 |
| :--- | :--- | :--- | :--- |
| **第一层** | `ThreadCache` | **无锁**（`__thread` TLS） | 处理 `<= 256 KB` 的热路径分配与释放；不足时按慢开始算法向 `CentralCache` 批量拉取，空闲过多时批量归还。 |
| **第二层** | `CentralCache` | **细粒度桶锁**（每个 `SpanList` 独立互斥锁） | 作为多线程共享的均衡层；将 `PageCache` 分配的 `Span` 切分为定长小块；向 `PageCache` 申请/归还时临时释放桶锁以降低竞争。 |
| **第三层** | `PageCache` | **整体互斥锁**（`_pageMtx`） | 以 `8 KB`（`1 << 13`）为一页管理 `1 ~ 128` 页的空闲 `Span`；负责大页拆分、空闲相邻页合并及与 OS 的交互。 |

---

## 内存对齐与哈希桶映射规则

`SizeClass` 对 `<= 256 KB` 的请求采用分段对齐（总计 `208` 个桶），在桶数量与内部碎片率之间取得平衡：

| 申请大小范围 | 对齐粒度 | 哈希桶下标范围 | 桶数量 | 最大内部碎片率 |
| :--- | :--- | :--- | :--- | :--- |
| `[1, 128]` | `8 B` | `[0, 16)` | 16 | —（小对象按指针字长对齐） |
| `(128, 1024]` | `16 B` | `[16, 72)` | 56 | `15 / 144 ≈ 10.42%` |
| `(1024, 8 KB]` | `128 B` | `[72, 128)` | 56 | `127 / 1152 ≈ 11.02%` |
| `(8 KB, 64 KB]` | `1024 B` | `[128, 184)` | 56 | `1023 / 9216 ≈ 11.10%` |
| `(64 KB, 256 KB]` | `8 KB` | `[184, 208)` | 24 | `8191 / 73728 ≈ 11.11%` |
| `> 256 KB` | `8 KB`（按页对齐） | 绕过 `ThreadCache`/`CentralCache` | — | 直接由 `PageCache` 或 OS 分配 |

---

## 关键实现细节

1. **Linux 8 KiB 对齐分配（[head/Common.h](head/Common.h)）**
   内存池以 `PAGE_SHIFT = 13`（`8 KiB`）作为页号换算单位，而 Linux 常见系统页为 `4 KiB`，直接调用 `mmap` 返回的地址可能仅按 `4 KiB` 对齐，导致 `(ptr >> 13) << 13` 丢失地址精度。`SystemAlloc` 额外多映射 `1` 个内存池页，计算出下一个 `8 KiB` 对齐边界后，通过 `munmap` 归还前后多余部分，保证返回区间严格按 `8 KiB` 对齐。

2. **64 位三层基数树（[head/PageMap.h](head/PageMap.h)）**
   64 位地址空间按 `8 KiB` 分页后页号共占 `64 - 13 = 51` 位。`TCMalloc_PageMap3<51>` 将其按 `17 + 17 + 17` 位分为三层，每层节点数组长度 `2^17`（单节点 `1 MiB`，通过 `SystemAlloc` 直接按页申请）。构造时仅分配根节点，第 2、3 层节点在向 OS 申请新页时通过 `Ensure()` 按需创建，兼顾内存占用与 `O(1)` 无锁查表性能。

3. **定长内存池（[head/ObjectPool.h](head/ObjectPool.h)）**
   `ObjectPool<T>` 每次向系统批量申请 `128 KB` 连续内存，通过自由链表复用释放对象并使用 placement `new` / 显式析构管理生命周期，用于替代系统 `new`/`delete` 创建 `ThreadCache` 与 `Span` 实例。

---

## 目录结构

```text
ConcurrentMemoryPool/
├── head/
│   ├── Common.h           # 公共常量、SystemAlloc/SystemFree、FreeList、Span/SpanList、SizeClass
│   ├── ConcurrentAlloc.h  # 对外核心接口 ConcurrentAlloc / ConcurrentFree
│   ├── ObjectPool.h       # 定长对象内存池（用于分配 ThreadCache、Span）
│   ├── ThreadCache.h      # 线程本地缓存声明与 TLS 指针
│   ├── CentralCache.h     # 中心缓存单例声明
│   ├── PageCache.h        # 页缓存单例声明
│   └── PageMap.h          # 64 位三层基数树（TCMalloc_PageMap3）
├── src/
│   ├── ThreadCache.cpp    # ThreadCache 分配、回收与慢开始批量拉取实现
│   ├── CentralCache.cpp   # CentralCache 细粒度桶锁、Span 切分与回收实现
│   └── PageCache.cpp      # PageCache Span 拆分、前后页合并与基数树维护实现
├── test/
│   ├── CMakeLists.txt     # CMake 构建脚本（静态库、单元测试、基准测试、ASan/TSan 选项）
│   ├── UnitTest.cpp       # 基础功能、多线程与大块内存单元测试
│   ├── Benchmark.cpp      # 多场景并发性能基准测试（malloc/free vs ConcurrentAlloc）
│   └── Benchmark2.cpp     # 简洁版多线程对比测试
└── README.md
```

---

## 快速开始

### 环境要求

- **操作系统**：64 位 Linux（x86_64）
- **编译器**：支持 C++11 的 GCC 或 Clang（如 `g++ 13.3`）
- **构建工具**：CMake >= 3.13、`pthread`

### 编译构建

CMake 配置位于 [test/CMakeLists.txt](test/CMakeLists.txt)，未指定构建类型时默认使用 `Release`（开启优化以保证基准测试准确），并自动导出 `compile_commands.json`：

```bash
git clone git@github.com:MeIrisw/ConcurrentMemoryPool.git
cd ConcurrentMemoryPool

# Release 构建（推荐用于性能测试）
cmake -S test -B build/test -DCMAKE_BUILD_TYPE=Release
cmake --build build/test -j
```

如需借助 Sanitizer 排查内存问题或数据竞争（`ENABLE_ASAN` 与 `ENABLE_TSAN` 互斥）：

```bash
# AddressSanitizer + UBSan
cmake -S test -B build/asan -DCMAKE_BUILD_TYPE=Debug -DENABLE_ASAN=ON
cmake --build build/asan -j

# ThreadSanitizer
cmake -S test -B build/tsan -DCMAKE_BUILD_TYPE=Debug -DENABLE_TSAN=ON
cmake --build build/tsan -j
```

### 运行测试

```bash
# 运行单元测试
./build/test/UnitTest
# 或通过 CTest 运行
ctest --test-dir build/test --output-on-failure

# 运行多场景性能基准测试
# 用法: ./build/test/Benchmark [单轮次数=10000] [线程数=4] [轮次=10]
./build/test/Benchmark
./build/test/Benchmark 10000 4 10

# 运行简洁版对比测试
./build/test/Benchmark2
```

### 代码接入示例

将 `head/` 加入头文件搜索路径，并链接静态库 `libConcurrentMemoryPool.a`（以及 `pthread`）：

```cpp
#include "ConcurrentAlloc.h"

int main() {
    // 小对象分配（<= 256 KB，走 ThreadCache 无锁热路径）
    void* p1 = ConcurrentAlloc(64);
    ConcurrentFree(p1);

    // 中大对象分配（256 KB ~ 1 MB，走 PageCache 按页分配并参与合并）
    void* p2 = ConcurrentAlloc(300 * 1024);
    ConcurrentFree(p2);

    // 超大对象分配（> 1 MB，直接向 OS 申请并在释放时归还 OS）
    void* p3 = ConcurrentAlloc(129 * 8 * 1024);
    ConcurrentFree(p3);
    return 0;
}
```

---

## 性能基准测试

以下数据来自 `./build/test/Benchmark`（使用 `std::chrono::steady_clock` 计时、起跑同步门保证多线程同时竞争、防止编译器优化空分配）在默认参数（`threads=4, rounds=10, ntimes=10000`）下的实测结果：

- **测试环境**：Ubuntu 24.04（Linux 6.8 x86_64）｜Intel Xeon Platinum（2 vCPU）｜`g++ 13.3.0`｜`Release` 构建

| 测试场景 | 总分配/释放对数 | 分配器 | Alloc (sum) | Free (sum) | Total (sum) | Wall Clock | 吞吐量 | 加速比 (Wall) |
| :--- | :---: | :--- | ---: | ---: | ---: | ---: | ---: | :---: |
| **Fixed Small (`16 B`)** | 400,000 | `malloc/free` | 20.41 ms | 7.70 ms | 28.12 ms | 9.79 ms | 40.86 M/s | — |
| | | `ConcurrentAlloc` | 15.11 ms | 9.61 ms | 24.72 ms | 6.59 ms | 60.69 M/s | **1.49x** |
| **Varied Small (`1 B ~ 8 KB`)** | 400,000 | `malloc/free` | 2738.74 ms | 254.54 ms | 2993.27 ms | 767.98 ms | 0.52 M/s | — |
| | | `ConcurrentAlloc` | 481.24 ms | 64.76 ms | 546.00 ms | 140.17 ms | 2.85 M/s | **5.48x** |
| **Varied Medium (`64 B ~ 64 KB`)** | 40,000 | `malloc/free` | 145.41 ms | 13.31 ms | 158.72 ms | 46.84 ms | 0.85 M/s | — |
| | | `ConcurrentAlloc` | 21.61 ms | 1.53 ms | 23.14 ms | 6.67 ms | 6.00 M/s | **7.02x** |

> 注：`Alloc/Free/Total (sum)` 为所有工作线程累计耗时，`Wall Clock` 为端到端实际耗时；在多尺寸混合并发场景下，得益于分段自由链表与基数树无锁映射，`ConcurrentAlloc` 相比 glibc `malloc/free` 具有显著优势。

---

## 当前局限与后续优化方向

1. **多翻译单元（TU）与跨线程释放支持**：[head/ThreadCache.h](head/ThreadCache.h) 中的 `pTLSThreadCache` 当前声明为 `static __thread`，若多个 `.cpp` 同时包含 [head/ConcurrentAlloc.h](head/ConcurrentAlloc.h) 会生成独立 TLS 指针副本；此外，若线程在未调用过 `ConcurrentAlloc` 的情况下直接 `ConcurrentFree` 其他线程分配的小对象，会因 `pTLSThreadCache == nullptr` 解引用空指针。后续可改为 `extern thread_local` 并在 `ConcurrentFree` 中按需初始化。
2. **线程退出时的资源回收**：当前线程销毁时不会自动将其 `ThreadCache` 剩余缓存块归还 `CentralCache`（也未回收 `ThreadCache` 对象本身），后续可通过 `thread_local` 析构器或 `pthread_key_create` 注册退出回调完善。
3. **基数树并发内存序**：`TCMalloc_PageMap3` 目前采用无锁读写普通指针，在高严格度并发检测（如 TSan）下可改为 `std::atomic`（`acquire`/`release` 语义）保证 C++11 内存模型下的严格无数据竞争。
4. **`PageCache` 物理内存归还策略**：目前仅对 `> 128` 页的大块直接 `munmap` 归还系统，`<= 128` 页的空闲 `Span` 会常驻缓存，后续可增加水位线控制或使用 `madvise(MADV_DONTNEED)` 释放闲置物理页。
5. **跨平台条件编译完善**：[head/Common.h](head/Common.h) 中的 `<pthread.h>`/`<unistd.h>` 与 `__thread` 当前为 Linux/POSIX 实现，后续可完全收敛到标准 C++11 `thread_local` 并完善 `_WIN32` 条件编译。
