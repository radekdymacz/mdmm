#pragma once
// A fixed-size array that lives on the heap: the per-track storage of the engine and the sequencer at the 128-track maximum (the voices alone
// are 4.3 MB, a PatternSet 1.8 MB) no longer fits an 8 MB main-thread stack when a test or a host keeps a Session as a local. The elements are
// built once, when the owner is built (off the audio thread); `reset()` rebuilds them in place and `operator=` copies element by element, so
// neither touches the allocator. Same interface as the std::array it replaces where the code uses it: [], begin / end, size, data, fill.
#include <algorithm>
#include <cstddef>
#include <memory>
#include <new>

namespace fna
{
    template<class T, size_t N>
    class HeapArray
    {
    public:
        HeapArray() : m_items(new T[N]()) {}
        HeapArray(const HeapArray& other) : m_items(new T[N]()) { *this = other; }
        HeapArray& operator=(const HeapArray& other)
        {
            if(this != &other) for(size_t i = 0; i < N; ++i) m_items[i] = other.m_items[i];
            return *this;
        }
        HeapArray(HeapArray&&) noexcept = default;
        HeapArray& operator=(HeapArray&&) noexcept = default;

        [[nodiscard]] static constexpr size_t size() { return N; }
        [[nodiscard]] T& operator[](const size_t i) { return m_items[i]; }
        [[nodiscard]] const T& operator[](const size_t i) const { return m_items[i]; }
        [[nodiscard]] T* data() { return m_items.get(); }
        [[nodiscard]] const T* data() const { return m_items.get(); }
        [[nodiscard]] T* begin() { return m_items.get(); }
        [[nodiscard]] T* end() { return m_items.get() + N; }
        [[nodiscard]] const T* begin() const { return m_items.get(); }
        [[nodiscard]] const T* end() const { return m_items.get() + N; }
        void fill(const T& value) { for(size_t i = 0; i < N; ++i) m_items[i] = value; }
        // Every element back to a freshly built one, in place (no temporary of the whole array on the stack, no allocation).
        void reset()
        {
            for(size_t i = 0; i < N; ++i) { m_items[i].~T(); new(static_cast<void*>(&m_items[i])) T(); }
        }
    private:
        std::unique_ptr<T[]> m_items;
    };
}
