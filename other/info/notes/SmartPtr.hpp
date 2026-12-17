#pragma once

#include <stdint.h>

// Minimal move/forward so the header has no std dependencies
template<typename T> struct RemoveRef      { using Type = T; };
template<typename T> struct RemoveRef<T&>  { using Type = T; };
template<typename T> struct RemoveRef<T&&> { using Type = T; };

template<typename T>
constexpr typename RemoveRef<T>::Type&& Move(T&& v) { return static_cast<typename RemoveRef<T>::Type&&>(v); }

template<typename T>
constexpr T&& Forward(typename RemoveRef<T>::Type& v) { return static_cast<T&&>(v); }

// ============================================================================
// UniquePtr — sole owner, move-only
// ============================================================================
template<typename T>
class UniquePtr
{
public:
    UniquePtr() = default;
    explicit UniquePtr(T* ptr) : m_ptr(ptr) {}
    ~UniquePtr() { delete m_ptr; }

    UniquePtr(const UniquePtr&) = delete;
    UniquePtr& operator=(const UniquePtr&) = delete;

    UniquePtr(UniquePtr&& other) : m_ptr(other.release()) {}
    UniquePtr& operator=(UniquePtr&& other)
    {
        if (this != &other)
            reset(other.release());
        return *this;
    }

    // Give up ownership without deleting
    T* release()
    {
        T* p = m_ptr;
        m_ptr = nullptr;
        return p;
    }

    // Delete current object, take ownership of a new one
    void reset(T* ptr = nullptr)
    {
        T* old = m_ptr;
        m_ptr = ptr;
        delete old; // after the swap, in case ~T() touches this pointer
    }

    T* get() const { return m_ptr; }
    T& operator*() const { return *m_ptr; }
    T* operator->() const { return m_ptr; }
    explicit operator bool() const { return m_ptr != nullptr; }

private:
    T* m_ptr = nullptr;
};

template<typename T, typename... Args>
UniquePtr<T> MakeUnique(Args&&... args)
{
    return UniquePtr<T>(new T(Forward<Args>(args)...));
}

// ============================================================================
// SharedPtr — reference counted, single-threaded (no atomics)
// ============================================================================
template<typename T>
class SharedPtr
{
public:
    SharedPtr() = default;
    explicit SharedPtr(T* ptr)
    {
        if (ptr)
        {
            m_ptr = ptr;
            m_count = new uint32_t(1);
        }
    }
    ~SharedPtr() { release(); }

    SharedPtr(const SharedPtr& other) : m_ptr(other.m_ptr), m_count(other.m_count)
    {
        if (m_count) ++(*m_count);
    }

    SharedPtr& operator=(const SharedPtr& other)
    {
        if (m_count != other.m_count)
        {
            release();
            m_ptr = other.m_ptr;
            m_count = other.m_count;
            if (m_count) ++(*m_count);
        }
        return *this;
    }

    SharedPtr(SharedPtr&& other) : m_ptr(other.m_ptr), m_count(other.m_count)
    {
        other.m_ptr = nullptr;
        other.m_count = nullptr;
    }

    SharedPtr& operator=(SharedPtr&& other)
    {
        if (this != &other)
        {
            release();
            m_ptr = other.m_ptr;
            m_count = other.m_count;
            other.m_ptr = nullptr;
            other.m_count = nullptr;
        }
        return *this;
    }

    void reset(T* ptr = nullptr) { SharedPtr(ptr).swap(*this); }

    void swap(SharedPtr& other)
    {
        T* p = m_ptr;           m_ptr = other.m_ptr;     other.m_ptr = p;
        uint32_t* c = m_count;  m_count = other.m_count; other.m_count = c;
    }

    T* get() const { return m_ptr; }
    T& operator*() const { return *m_ptr; }
    T* operator->() const { return m_ptr; }
    uint32_t useCount() const { return m_count ? *m_count : 0; }
    explicit operator bool() const { return m_ptr != nullptr; }

private:
    void release()
    {
        if (m_count && --(*m_count) == 0)
        {
            delete m_ptr;
            delete m_count;
        }
        m_ptr = nullptr;
        m_count = nullptr;
    }

private:
    T* m_ptr = nullptr;
    uint32_t* m_count = nullptr;
};

template<typename T, typename... Args>
SharedPtr<T> MakeShared(Args&&... args)
{
    return SharedPtr<T>(new T(Forward<Args>(args)...));
}
