#pragma once

#include <cstddef>
#include <memory>
#include <new>
#include <utility>

namespace erhe::utility {

template<class T, std::size_t Size, std::size_t Align = alignof(std::max_align_t)>
class Pimpl_ptr
{
private:
    alignas(Align) std::byte storage[Size];

    T* ptr() noexcept {
        return std::launder(reinterpret_cast<T*>(storage));
    }

    const T* ptr() const noexcept {
        return std::launder(reinterpret_cast<const T*>(storage));
    }

public:
    template<class... Args>
    explicit Pimpl_ptr(Args&&... args)
    {
        std::construct_at(ptr(), std::forward<Args>(args)...);
    }

    ~Pimpl_ptr()
    {
        std::destroy_at(ptr());
    }

    Pimpl_ptr(const Pimpl_ptr& other)
    {
        std::construct_at(ptr(), *other);
    }

    Pimpl_ptr(Pimpl_ptr&& other)
    {
        std::construct_at(ptr(), std::move(*other));
    }

    Pimpl_ptr& operator=(const Pimpl_ptr& other)
    {
        **this = *other;
        return *this;
    }

    Pimpl_ptr& operator=(Pimpl_ptr&& other)
    {
        **this = std::move(*other);
        return *this;
    }

    T& operator*() noexcept { return *ptr(); }
    const T& operator*() const noexcept { return *ptr(); }

    T* operator->() noexcept { return ptr(); }
    const T* operator->() const noexcept { return ptr(); }

    friend void swap(Pimpl_ptr& lhs, Pimpl_ptr& rhs) noexcept
    {
        using std::swap;
        swap(*lhs, *rhs);
    }
};
} // namespace erhe::utility
