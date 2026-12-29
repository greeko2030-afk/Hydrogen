#pragma once
#include <cstddef>
#include <memory>
#include <new>
#include <type_traits>

namespace hg {

// Bump allocator. One instance belongs to one thread.
class Arena {
public:
    explicit Arena(std::size_t capacity)
        : data_(std::make_unique<std::byte[]>(capacity)), capacity_(capacity) {}

    template <class T>
    T* allocate(std::size_t count) {
        static_assert(std::is_trivially_destructible_v<T>);
        if (count > capacity_ / sizeof(T)) throw std::bad_alloc();
        void* p = data_.get() + used_;
        std::size_t space = capacity_ - used_;
        if (!std::align(alignof(T), count * sizeof(T), p, space)) throw std::bad_alloc();
        used_ = capacity_ - space + count * sizeof(T);
        T* first = static_cast<T*>(p);
        for (std::size_t i = 0; i < count; ++i) ::new (first + i) T();
        return first;
    }

    void reset() { used_ = 0; }
    [[nodiscard]] std::size_t used() const { return used_; }

private:
    std::unique_ptr<std::byte[]> data_;
    std::size_t capacity_;
    std::size_t used_ = 0;
};

} // namespace hg
