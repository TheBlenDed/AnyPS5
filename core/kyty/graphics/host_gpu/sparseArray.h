#ifndef EMULATOR_SRC_GRAPHICS_HOST_GPU_SPARSEARRAY_H_
#define EMULATOR_SRC_GRAPHICS_HOST_GPU_SPARSEARRAY_H_

#include <atomic>
#include <cstddef>
#include <memory>
#include <vector>

namespace Libs::Graphics {

template <typename T, size_t Size, size_t LeafBits = 10>
class SparseAtomicArray final {
public:
	static constexpr size_t LeafSize = size_t {1} << LeafBits;
	static constexpr size_t LeafMask = LeafSize - 1u;
	static constexpr size_t RootSize = (Size + LeafMask) / LeafSize;

	struct ConstSlot final {
		const SparseAtomicArray* owner = nullptr;
		size_t                   index = 0;

		[[nodiscard]] T load(std::memory_order order = std::memory_order_seq_cst) const noexcept {
			return owner->Load(index, order);
		}
	};

	SparseAtomicArray(): m_roots(std::make_unique<std::atomic<std::atomic<T>*>[]>(RootSize)) {}

	~SparseAtomicArray() {
		if (!m_roots) return;
		for (size_t i = 0; i < RootSize; ++i) {
			delete[] m_roots[i].load(std::memory_order_relaxed);
		}
	}

	SparseAtomicArray(const SparseAtomicArray&)            = delete;
	SparseAtomicArray& operator=(const SparseAtomicArray&) = delete;

	[[nodiscard]] T Load(size_t index, std::memory_order order = std::memory_order_acquire) const noexcept {
		if (index >= Size) return T {};
		const auto* leaf = m_roots[index >> LeafBits].load(std::memory_order_acquire);
		return leaf != nullptr ? leaf[index & LeafMask].load(order) : T {};
	}

	void Store(size_t index, T value, std::memory_order order = std::memory_order_release) {
		if (index >= Size) return;
		auto& slot = m_roots[index >> LeafBits];
		auto* leaf = slot.load(std::memory_order_acquire);
		if (leaf == nullptr) {
			auto* created = new std::atomic<T>[LeafSize] {};
			if (slot.compare_exchange_strong(leaf, created, std::memory_order_acq_rel)) {
				leaf = created;
			} else {
				delete[] created;
			}
		}
		leaf[index & LeafMask].store(value, order);
	}

	[[nodiscard]] ConstSlot operator[](size_t index) const noexcept { return {this, index}; }

private:
	std::unique_ptr<std::atomic<std::atomic<T>*>[]> m_roots;
};

template <typename T, size_t LeafBits = 10>
class SparseDynamicArray final {
public:
	static constexpr size_t LeafSize = size_t {1} << LeafBits;
	static constexpr size_t LeafMask = LeafSize - 1u;

	explicit SparseDynamicArray(size_t size = 0)
	    : m_size(size), m_roots((size + LeafMask) / LeafSize) {}

	[[nodiscard]] T Load(size_t index) const noexcept {
		if (index >= m_size) return T {};
		const auto& leaf = m_roots[index >> LeafBits];
		return leaf ? leaf[index & LeafMask] : T {};
	}

	void Store(size_t index, T value) {
		if (index >= m_size) return;
		auto& leaf = m_roots[index >> LeafBits];
		if (!leaf) {
			if (value == T {}) return;
			leaf = std::make_unique<T[]>(LeafSize);
		}
		leaf[index & LeafMask] = value;
	}

private:
	size_t                              m_size = 0;
	std::vector<std::unique_ptr<T[]>>   m_roots;
};

}

#endif
