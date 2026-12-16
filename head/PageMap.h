#ifndef PAGE_MAP_H
#define PAGE_MAP_H

#include"Common.h"

/*基数树直接用的tcmalloc的源码，可能需要改造*/

// // Single-level array 单层基数树 满足32位
// template <int BITS> // 表示所有页号所需要的位数
// class TCMalloc_PageMap1 {
// private:
// static const int LENGTH = 1 << BITS;
// void** array_;

// public:
// 	typedef uintptr_t Number;

// 	explicit TCMalloc_PageMap1() {
		
// 		// array_中存放的都是span*，也就是存放的都是指针，每个页号对应一个span*，也就是(总页数 * 指针大小)
// 		// 假设这里是32位的，4左移19，等价于4左移6位再左移13位，也就是256左移13位，也就是256页
// 		size_t size = sizeof(void*) << BITS;
		
// 		// 那么这里在对其size的时候，size是大于256KB的，就会按照一页进行对齐，不过size已经是256页了，已
// 		// 经是对齐的数了，所以size是等于alignsize的
// 		size_t alignSize = SizeClass::_RoundUp(size, 1 << PAGE_SHIFT);
		
// 		//cout << size << ' ' << alignSize << endl;

// 		// 这里数组要直接开256页，也就是256 * 8KB，即2048KB，也就是2MB
// 		array_ = (void**)SystemAlloc(alignSize >> PAGE_SHIFT);
// 		memset(array_, 0, sizeof(void*) << BITS);
// 	}

// 	// Return the current value for KEY.  Returns NULL if not yet set,
// 	// or if k is out of range.
// 	void* get(Number k) const {
// 		if ((k >> BITS) > 0)
// 		{	// 通过页号找对应的span，如果页号位数超过19，那就是不可能的情况
// 			return NULL;
// 		}
// 		return array_[k];
// 	}

// 	// REQUIRES "k" is in range "[0,2^BITS-1]".
// 	// REQUIRES "k" has been ensured before.
// 	//
// 	// Sets the value 'v' for key 'k'.
// 	void set(Number k, void* v) {
// 		array_[k] = v;	// 将页号设置为对应span
// 	}
// };



// // Two-level radix tree  满足32位
// template <int BITS>
// class TCMalloc_PageMap2 {
// private:
// 	// Put 32 entries in the root and (2^BITS)/32 entries in each leaf.
// 	static const int ROOT_BITS = 5; // 32位下前5位搞一个第一层的数组
// 	static const int ROOT_LENGTH = 1 << ROOT_BITS;

// 	static const int LEAF_BITS = BITS - ROOT_BITS; // 32位下后14位搞成第二层的数组
// 	static const int LEAF_LENGTH = 1 << LEAF_BITS;

// 	// Leaf node
// 	struct Leaf { // 叶子就是后14位的数组
// 		void* values[LEAF_LENGTH];
// 	};

// 	Leaf* root_[ROOT_LENGTH];             // 根就是前5位的数组
// public:
// 	typedef uintptr_t Number;

// 	//explicit TCMalloc_PageMap2(void* (*allocator)(size_t)) {
// 	explicit TCMalloc_PageMap2() { // 直接把所有的空间都开好
// 		memset(root_, 0, sizeof(root_));
// 		PreallocateMoreMemory(); // 直接开2M的span*全开出来
// 	}

// 	void* get(Number k) const {
// 		const Number i1 = k >> LEAF_BITS;
// 		const Number i2 = k & (LEAF_LENGTH - 1);
// 		if ((k >> BITS) > 0 || root_[i1] == NULL) {
// 			return NULL;
// 		}
// 		return root_[i1]->values[i2];
// 	}

// 	void set(Number k, void* v) {
// 		const Number i1 = k >> LEAF_BITS;
// 		const Number i2 = k & (LEAF_LENGTH - 1);
// 		assert(i1 < ROOT_LENGTH);
// 		root_[i1]->values[i2] = v;
// 	}

// 	// 确保从start开始往后的n页空间开好了
// 	bool Ensure(Number start, size_t n) {
// 		for (Number key = start; key <= start + n - 1;) {
// 			const Number i1 = key >> LEAF_BITS;

// 			// Check for overflow
// 			if (i1 >= ROOT_LENGTH)
// 				return false;

// 			// 如果没开好就开空间
// 			if (root_[i1] == NULL) {
// 				static ObjectPool<Leaf>	leafPool;
// 				Leaf* leaf = (Leaf*)leafPool.New();

// 				memset(leaf, 0, sizeof(*leaf));
// 				root_[i1] = leaf;
// 			}

// 			// Advance key past whatever is covered by this leaf node
// 			key = ((key >> LEAF_BITS) + 1) << LEAF_BITS;
// 		}
// 		return true;
// 	}

// 	// 提前开好空间，这里就把2M的直接开好
// 	void PreallocateMoreMemory() {
// 		// Allocate enough to keep track of all possible pages
// 		Ensure(0, 1 << BITS);
// 	}
// };

// Three-level radix tree 三层基数树 满足在64、32位下
template <int BITS>
class TCMalloc_PageMap3 {
private:
	// How many bits should we consume at each interior level
	static const int INTERIOR_BITS = (BITS + 2) / 3; // Round-up  前两层各占多少位（向上取整）
	static const int INTERIOR_LENGTH = 1 << INTERIOR_BITS;  

	// How many bits should we consume at leaf level
	static const int LEAF_BITS = BITS - 2 * INTERIOR_BITS;   // 叶子层占多少位
	static const int LEAF_LENGTH = 1 << LEAF_BITS;

	// Interior node 第 1、2 层节点：存下一层指针
	struct Node {
		Node* ptrs[INTERIOR_LENGTH];
	};

	// Leaf node 第 3 层叶子节点：存 Span*（void*）
	struct Leaf {
		void* values[LEAF_LENGTH];
	};

	Node* root_;                          // Root of radix tree 根节点
	//void* (*allocator_)(size_t);          // Memory allocator

	// Node* NewNode() {
	// 	Node* result = reinterpret_cast<Node*>((*allocator_)(sizeof(Node)));
	// 	if (result != NULL) {
	// 		memset(result, 0, sizeof(*result));
	// 	}
	// 	return result;
	// }

     // 统一用项目的 SystemAlloc 按页申请并清零（不依赖 malloc，也不受 ObjectPool 128KB 限制）
    static void* AllocAndZero(size_t bytes) {
        size_t alignSize = SizeClass::_RoundUp(bytes, 1 << PAGE_SHIFT);
        void* ptr = SystemAlloc(alignSize >> PAGE_SHIFT);
        memset(ptr, 0, bytes);
        return ptr;
    }

    Node* NewNode() {
        return reinterpret_cast<Node*>(AllocAndZero(sizeof(Node)));
    }

    Leaf* NewLeaf() {
        return reinterpret_cast<Leaf*>(AllocAndZero(sizeof(Leaf)));
    }

public:
	typedef uintptr_t Number;

	// explicit TCMalloc_PageMap3(void* (*allocator)(size_t)) {
	// 	allocator_ = allocator;
	// 	root_ = NewNode();
	// }

    explicit TCMalloc_PageMap3() {
        // 构造时只开第 1 层根节点（51位下仅 1 MiB），第 2、3 层按需用 Ensure 开
        root_ = NewNode();
    }
    
    // 查：通过页号找 Span*，未映射或未开节点返回 nullptr
	void* get(Number k) const {
		const Number i1 = k >> (LEAF_BITS + INTERIOR_BITS);
		const Number i2 = (k >> LEAF_BITS) & (INTERIOR_LENGTH - 1);
		const Number i3 = k & (LEAF_LENGTH - 1);
		if ((k >> BITS) > 0 ||
			root_->ptrs[i1] == NULL || root_->ptrs[i1]->ptrs[i2] == NULL) {
			return NULL;
		}
		return reinterpret_cast<Leaf*>(root_->ptrs[i1]->ptrs[i2])->values[i3];
	}

    // 写：将页号 k 映射到 v（要求之前已经对 k 调过 Ensure）
	void set(Number k, void* v) {
		assert((k >> BITS) == 0);
		const Number i1 = k >> (LEAF_BITS + INTERIOR_BITS);
		const Number i2 = (k >> LEAF_BITS) & (INTERIOR_LENGTH - 1);
		const Number i3 = k & (LEAF_LENGTH - 1);
        assert(root_->ptrs[i1] != nullptr && root_->ptrs[i1]->ptrs[i2] != nullptr);
		reinterpret_cast<Leaf*>(root_->ptrs[i1]->ptrs[i2])->values[i3] = v;
	}

    // 确保 [start, start + n - 1] 这 n 个页号对应的第 2、3 层节点都已经开好，没开的就在这儿开
	bool Ensure(Number start, size_t n) {
		for (Number key = start; key <= start + n - 1;) {
			const Number i1 = key >> (LEAF_BITS + INTERIOR_BITS);
			const Number i2 = (key >> LEAF_BITS) & (INTERIOR_LENGTH - 1);

			// Check for overflow
			if (i1 >= INTERIOR_LENGTH || i2 >= INTERIOR_LENGTH)
				return false;

			// Make 2nd level node if necessary
			if (root_->ptrs[i1] == NULL) {
				Node* node = NewNode();
				if (node == NULL) return false;
				root_->ptrs[i1] = node;
			}

			// Make leaf node if necessary
			if (root_->ptrs[i1]->ptrs[i2] == NULL) {
				//Leaf* leaf = reinterpret_cast<Leaf*>((*allocator_)(sizeof(Leaf)));
                Leaf* leaf = NewLeaf();
				if (leaf == NULL) return false;
				root_->ptrs[i1]->ptrs[i2] = reinterpret_cast<Node*>(leaf);
			}

			// Advance key past whatever is covered by this leaf node
			key = ((key >> LEAF_BITS) + 1) << LEAF_BITS;
		}
		return true;
	}

	// void PreallocateMoreMemory() {
	// }
};


#endif