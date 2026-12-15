#include "PageCache.h"
#include "Common.h"

PageCache PageCache::_sInst;   //单例对象

// pc从_spanLists中拿出来一个k页的span
Span* PageCache::NewSpan(size_t k)
{
    assert(k > 0);

    // 如果单次申请的页数超过128页时需要向OS申请
    if(k > PAGE_NUM - 1)
    {
        void* ptr = SystemAlloc(k);
        //Span* span = new Span;
        Span* span = _spanPool.New();  // 用定长内存池开空间

        span->_pageID = ((PageID)ptr >> PAGE_SHIFT); 
        span->_n = k;

        //_idSpanMap[span->_pageID] = span;
        // 先确保该页号对应的二、三层节点开好，再 set
        _idSpanMap.Ensure(span->_pageID, span->_n);
        _idSpanMap.set(span->_pageID, span);

        return span;
    }

    // <1> k号桶中有span
    if(!_spanLists[k].Empty())
    { // 直接返回该桶中的第一个span
        Span* span = _spanLists[k].PopFront();

      // 记录分配出去的span管理的页号和其地址的映射关系
      for(PageID i = 0; i < span->_n; ++i)
      { // n页的空间全部映射都是span地址
            //_idSpanMap[span->_pageID + i] = span;
            _idSpanMap.set(span->_pageID + i, span);
      }

      return span;
    }
   
    // <2> k号桶中没有span，但后面的桶中有span
    for(int i = k + 1; i < PAGE_NUM; ++i)
    {
        // i号桶中有span
        if(!_spanLists[i].Empty())
        {
            Span* nSpan = _spanLists[i].PopFront();

            // 将这个Span切分为一个k页和一个n-k页的span
            // Span的空间是需要新建的，因为划分后需要两个span来管理页，上面只有一个span和页空间
            //Span* kSpan = new Span;
            Span* kSpan = _spanPool.New();   // 用定长内存池开空间

            // 分一个k页的span
            kSpan->_pageID = nSpan->_pageID;
            kSpan->_n = k;

            // 和一个n-k页的span
            nSpan->_pageID += k;
            nSpan->_n -= k;

			// n - k页的放回对应哈希桶中
            _spanLists[nSpan->_n].PushFront(nSpan);

            // 再把n-k页的span边缘页映射一下，方便后续回收之后合并
            // _idSpanMap[nSpan->_pageID] = nSpan;
            // _idSpanMap[nSpan->_pageID + nSpan->_n - 1] = nSpan;
            _idSpanMap.set(nSpan->_pageID, nSpan);
            _idSpanMap.set(nSpan->_pageID + nSpan->_n - 1, nSpan);

            // 记录kSpan管理的页号和其地址的映射关系
            for(PageID i = 0; i < kSpan->_n; ++i)
            {
                // 
                // 
                // _idSpanMap[kSpan->_pageID + i] = kSpan;
                _idSpanMap.set(kSpan->_pageID + i, kSpan);
            }

            return kSpan;
        }
    }
    
    // <3> k号桶和后面的桶中都没有span
    // 直接向系统申请128页的空间
    void* ptr = SystemAlloc(PAGE_NUM - 1);

    // 开一个新的span用来维护这块空间
    //Span* bigSpan = new Span;
    Span* bigSpan = _spanPool.New();   // 用定长内存池开空间

    /* 只需要修改_pageID和_n即可,
	系统调用接口申请空间的时候一定能保证申请的空间是对齐的*/
    bigSpan->_pageID = ((PageID)ptr) >> PAGE_SHIFT;
    bigSpan->_n = PAGE_NUM - 1;

    // 一次性把这 128 页在三层基数树里的节点全部开好！
    // 下面递归走 <2> 切分，以及将来归还合并，就都不需要再 Ensure 了
    _idSpanMap.Ensure(bigSpan->_pageID, bigSpan->_n);

    // 将这个span放到对应哈希桶中
    _spanLists[PAGE_NUM - 1].PushFront(bigSpan);

    // 递归再次申请k页的span，这次递归一定会走<2>的逻辑
    return NewSpan(k);
}

// 通过页地址找到span
Span* PageCache::MapObjectToSpan(void* obj)
{
    // 通过块地址找到页号
    PageID id = (((PageID)obj) >> PAGE_SHIFT);

    // 智能锁
    // std::unique_lock<std::mutex> lc(_pageMtx);
    // 通过哈希找到页号对应的span
    // auto ret = _idSpanMap.find(id);

    Span* ret = (Span*)_idSpanMap.get(id);

    if(ret != _idSpanMap.end())
    {
        return ret->second;
    }
    else
    {
        assert(false);
        return nullptr;
    }
}

// 管理cc还回来的span
void PageCache::ReleaseSpanToPageCache(Span* span)
{
    // 如果大于128页直接还给OS
    if(span->_n > PAGE_NUM - 1)
    {
        void* ptr = (void*)(span->_pageID << PAGE_SHIFT);
        _idSpanMap.set(span->_pageID, nullptr);     // 避免后续相邻 span 合并时读到悬空指针
        SystemFree(ptr, span->_n);    // 调用系统释放空间的接口
        //delete span;   // 记得delete掉span
        _spanPool.Delete(span);  // 用定长内存池删除span

        return;
    }

    // 向左不断合并
    while(1)
    {
        PageID leftID = span->_pageID - 1;   // 拿到左边相邻span右边界ID
        //auto ret = _idSpanMap.find(leftID);  // 根据ID找到对应span,ret->second才是span地址
        Span* lestSpan = (Span*)_idSpanMap.get(leftID);

        // 没有相邻span，停止合并
        // if(ret == _idSpanMap.end())
        // {
        //     break;
        // }
        if(leftSpan == nullptr)
        {
            break;
        }

        // Span* leftSpan = ret->second;
        // 相邻span在cc中，停止合并
        if(leftSpan->_isUse == true)
        {
            break;
        }

        // 相邻span与当前span合并后超过128页，停止合并
        if(leftSpan->_n + span->_n > PAGE_NUM - 1)
        {
            break;
        }

        // 当前span与相邻span进行合并
        span->_pageID = leftSpan->_pageID;
        span->_n += leftSpan->_n;

        _spanLists[leftSpan->_n].Erase(leftSpan);  // 将相邻span对象从桶中删掉
        // delete leftSpan; // delete掉相邻span对象，因为span对象是new出来的
        _spanPool.Delete(leftSpan);   // 用定长内存池删除span
    }

    // 向右不断合并
    while(1)
    {
        PageID rightID = span->_pageID + span->_n;   // 拿到右边相邻span左边界ID
        //auto it = _idSpanMap.find(rightID);  // 根据ID找到对应span,ret->second才是span地址
        Span* rightSpan = (Span*)_idSpanMap.get(rightID);

        // 没有相邻span，停止合并
        // if(it == _idSpanMap.end())
        // {
        //     break;
        // }
        if(rightSpan == nullptr)
        {
            break;
        }

        // Span* rightSpan = it->second;
        // 相邻span在cc中，停止合并
        if(rightSpan->_isUse == true)
        {
            break;
        }

        // 相邻span与当前span合并后超过128页，停止合并
        if(rightSpan->_n + span->_n > PAGE_NUM - 1)
        {
            break;
        }

        // 当前span与相邻span进行合并
        span->_n += rightSpan->_n;

        _spanLists[rightSpan->_n].Erase(rightSpan);  // 将相邻span对象从桶中删掉
        //delete rightSpan; // 删掉相邻span对象
        _spanPool.Delete(rightSpan);   // 用定长内存池删除span
    }

    //合并完毕，将当前span挂到对应桶中
    _spanLists[span->_n].PushFront(span);
    span->_isUse = false; // 从cc返回到pc，isUse改为false

    // 映射当前span的边缘页，后续还可以对这个span合并
    // _idSpanMap[span->_pageID] = span;
    // _idSpanMap[span->_pageID + span->_n - 1] = span;
    _idSpanMap.set(span->_pageID, span);
    _idSpanMap.set(span->_pageID + span->_n - 1, span);
}