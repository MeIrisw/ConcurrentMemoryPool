#ifndef PAGE_CACHE_H
#define PAGE_CACHE_H

#include "Common.h"
#include "ObjectPool.h"
#include "PageMap.h"

class PageCache
{
public:
    // 饿汉单例
    static PageCache* GetInstance()
    {
        return &_sInst;
    }

    // pc从_spanLists中拿出来一个k页的span
    Span* NewSpan(size_t k);

    // 通过页地址找到span
    Span* MapObjectToSpan(void* obj);

    // 管理cc还回来的空间
    void ReleaseSpanToPageCache(Span* span);

private:
    SpanList _spanLists[PAGE_NUM];    // pc中的哈希表

    // 哈希映射，用来快速通过页号找到对应span
    //std::unordered_map<PageID, Span*> _idSpanMap;
    TCMalloc_PageMap3<64 - PAGE_SHIFT> _idSpanMap;

    ObjectPool<Span> _spanPool;    // 创建span的定长内存池
public:
    std::mutex _pageMtx;        // pc整体的锁

private: // 单例，构造私有，拷构，赋构去掉
    PageCache()
    {}

    PageCache(const PageCache& pc) = delete;
    PageCache& operator = (const PageCache& pc) = delete;

    static PageCache _sInst;    //饿汉模式单例对象

};



#endif