#ifndef  CONCURRENT_ALLOC_H
#define CONCURRENT_ALLOC_H

#include "Common.h"
#include "ObjectPool.h"
#include "ThreadCache.h"
#include "PageCache.h"

// 整个项目直接调用的两个接口
// 即tcmalloc，线程调用这个函数来申请空间
static void* ConcurrentAlloc(size_t size)
{
    // 如果申请空间大于256KB，直接找pc要
    if(size > MAX_BYTES)
    {
        size_t alignSize = SizeClass::RoundUp(size); // 按照页大小对齐
        size_t k = alignSize >> PAGE_SHIFT;     // 算出来对齐之后要多少页

        PageCache::GetInstance()->_pageMtx.lock(); 
        Span* span = PageCache::GetInstance()->NewSpan(k);  // 直接向pc要
        span->_objSize = alignSize;  // 记录span管理页切成的块大小，这里就是整块的大小
        span->_isUse = true;         // 防止使用中的span被相邻span合并
        PageCache::GetInstance()->_pageMtx.unlock();

        void* ptr = (void*)(span->_pageID << PAGE_SHIFT);   //通过获得到的span来提供空间,注意span只是用来管理内存的“元数据结构”，两者通过页号建立联系，大小没那么大，不是那块内存本身
        return ptr;
    }
    else 
    {
        // 因为pTLSThreadCache是TLS的，每个线程都有一个，不会竞争，所以不存在线程安全问题
        if(pTLSThreadCache == nullptr)
        {
            //pTLSThreadCache = new ThreadCache;   // 此时每个线程就有了一个ThreadChche对象

            // 用定长内存池来申请空间
            static ObjectPool<ThreadCache> objPool; 
            objPool._poolMtx.lock();    // 加锁，不然多线程可能申请到空指针
            pTLSThreadCache = objPool.New();
            objPool._poolMtx.unlock();
        }

        return pTLSThreadCache->Allocate(size);
    }

}

// 线程调用这个函数用来回收空间
static void ConcurrentFree(void* ptr)
{
    assert(ptr);

    Span* span = PageCache::GetInstance()->MapObjectToSpan(ptr);  // 找到对应span
    size_t size = span->_objSize;  //获取ptr所指空间大小

    // size大于256KB直接释放到pc
    if(size > MAX_BYTES)
    {
        PageCache::GetInstance()->_pageMtx.lock();
        PageCache::GetInstance()->ReleaseSpanToPageCache(span);
        PageCache::GetInstance()->_pageMtx.unlock();
    }
    else   // 不是大于256KB就正常释放到tc
    {
        pTLSThreadCache->Deallocate(ptr, size);
    }
   
}


#endif