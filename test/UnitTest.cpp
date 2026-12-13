#include "ConcurrentAlloc.h"
#include <thread>  //使用C++的std::thread

//线程1
void Alloc1()
{
    for(int i = 0;i < 5; ++i)
    {
        ConcurrentAlloc(6);
    }
}

//线程2
void Alloc2()
{
    for(int i = 0;i < 5; ++i)
    {
        ConcurrentAlloc(7);
    }
}


void AllocTest()
{
    std::thread t1(Alloc1);
    std::thread t2(Alloc2);

    t1.join();
    t2.join();
}

void ConcurrentAllocTest1()
{
	void* ptr1 = ConcurrentAlloc(5);
	void* ptr2 = ConcurrentAlloc(8);
	void* ptr3 = ConcurrentAlloc(4);
	void* ptr4 = ConcurrentAlloc(6);
	void* ptr5 = ConcurrentAlloc(3);
	void* ptr6 = ConcurrentAlloc(3);
	void* ptr7 = ConcurrentAlloc(3);

	std::cout << ptr1 << std::endl;
	std::cout << ptr2 << std::endl;
	std::cout << ptr3 << std::endl;
	std::cout << ptr4 << std::endl;
	std::cout << ptr5 << std::endl;
	std::cout << ptr6 << std::endl;
	std::cout << ptr7 << std::endl;
}

void ConcurrentAllocTest2()
{
	for (int i = 0; i < 1024; ++i)
	{
		void* ptr = ConcurrentAlloc(5);
		std::cout << ptr << std::endl;
	}

	void* ptr = ConcurrentAlloc(3);
	std::cout << "-----" << ptr << std::endl;
}

void TestConcurrentFree1()
{
	void* ptr1 = ConcurrentAlloc(5);
	void* ptr2 = ConcurrentAlloc(8);
	void* ptr3 = ConcurrentAlloc(4);
	void* ptr4 = ConcurrentAlloc(6);
	void* ptr5 = ConcurrentAlloc(3);
	void* ptr6 = ConcurrentAlloc(3);
	void* ptr7 = ConcurrentAlloc(3);

	std::cout << ptr1 << std::endl;
	std::cout << ptr2 << std::endl;
	std::cout << ptr3 << std::endl;
	std::cout << ptr4 << std::endl;
	std::cout << ptr5 << std::endl;
	std::cout << ptr6 << std::endl;
	std::cout << ptr7 << std::endl;

	CoucurrentFree(ptr1, 5);
	CoucurrentFree(ptr2, 8);
	CoucurrentFree(ptr3, 4);
	CoucurrentFree(ptr4, 6);
	CoucurrentFree(ptr5, 3);
	ConcurrentFree(ptr6, 3);
	ConcurrentFree(ptr7, 3);

}

void MultiThreadAlloc1()
{
	std::vector<void*> v;
	for(size_t i = 0; i < 7; ++i)  // 申请7次，正好单个线程能走到pc回收cc中span的那一步
	{
		void* ptr = ConcurrentAlloc(6); // 申请的都是8B的块空间
		v.push_back(ptr);
	}

	for(auto e : v)
	{
		ConcurrentFree(e, 6);
	}
}

void MultiThreadAlloc2()
{
	std::vector<void*> v;
	for(size_t i = 0; i < 7; ++i)  
	{
		void* ptr = ConcurrentAlloc(16); // 申请的都是16B的块空间
		v.push_back(ptr);
	}

	for(int i = 0; i < 7; ++i)
	{
		ConcurrentFree(v[i], 16);
	}
}

void TestMultiThread()
{
	std::thread t1(MultiThreadAlloc1);
	std::thread t2(MultiThreadAlloc2);

	t1.join();
	t2.join();
}

void BigAlloc()
{
	void* p1 = ConcurrentAlloc(257 * 1024);
	ConcurrentFree(p1, 257 * 1024);

	void* p2 = ConcurrentAlloc(129 * 8 * 1024);
	ConcurrentFree(p2, 129 * 8 * 1024);
}

int main(int argc,const char* argv[])
{
    //ConcurrentAllocTest1();
	//TestMultiThread();
	BigAlloc();

    return 0;
}