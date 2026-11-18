// Linux: Microsoft::WRL::ComPtr for the DXVK Native COM interfaces (after PR #47's
// dxvk_native_com_ptr.h, iotlineage), with the WRL members the renderer uses.
#pragma once
#include <windows.h>
#include <cstddef>
#include <memory>
#include <utility>

namespace Microsoft::WRL {

template <typename T> class ComPtr {
public:
    using InterfaceType = T;
    ComPtr() = default;
    ComPtr(std::nullptr_t) {}
    template <typename U> ComPtr(U* p) : ptr_(p) { if (ptr_) ptr_->AddRef(); }
    ComPtr(const ComPtr& other) : ComPtr(other.ptr_) {}
    template <typename U> ComPtr(const ComPtr<U>& other) : ComPtr(other.Get()) {}
    ComPtr(ComPtr&& other) noexcept : ptr_(std::exchange(other.ptr_, nullptr)) {}
    ~ComPtr() { Reset(); }

    ComPtr& operator=(const ComPtr& other) {
        if (this != std::addressof(other)) { T* p = other.ptr_; if (p) p->AddRef(); Reset(); ptr_ = p; }
        return *this;
    }
    ComPtr& operator=(ComPtr&& other) noexcept {
        if (this != std::addressof(other)) { Reset(); ptr_ = std::exchange(other.ptr_, nullptr); }
        return *this;
    }
    ComPtr& operator=(T* p) { if (p) p->AddRef(); Reset(); ptr_ = p; return *this; }
    ComPtr& operator=(std::nullptr_t) { Reset(); return *this; }

    T* Get() const { return ptr_; }
    T* operator->() const { return ptr_; }
    explicit operator bool() const { return ptr_ != nullptr; }
    T** operator&() { Reset(); return &ptr_; }
    T** GetAddressOf() { return &ptr_; }
    T* const* GetAddressOf() const { return &ptr_; }
    T** ReleaseAndGetAddressOf() { Reset(); return &ptr_; }
    T* Detach() { return std::exchange(ptr_, nullptr); }
    void Attach(T* p) { Reset(); ptr_ = p; }
    void Swap(ComPtr& other) { std::swap(ptr_, other.ptr_); }
    unsigned long Reset() { unsigned long r = 0; if (ptr_) r = ptr_->Release(); ptr_ = nullptr; return r; }
    HRESULT CopyTo(T** out) const { if (!out) return E_POINTER; *out = ptr_; if (ptr_) ptr_->AddRef(); return S_OK; }
    template <typename U> HRESULT As(ComPtr<U>* out) const {
        if (!out) return E_POINTER;
        out->Reset();
        return ptr_ ? ptr_->QueryInterface(__uuidof(U), reinterpret_cast<void**>(out->GetAddressOf())) : E_POINTER;
    }
    template <typename U> HRESULT As(U** out) const {
        if (!out) return E_POINTER;
        *out = nullptr;
        return ptr_ ? ptr_->QueryInterface(__uuidof(U), reinterpret_cast<void**>(out)) : E_POINTER;
    }
    friend bool operator==(const ComPtr& a, const ComPtr& b) { return a.ptr_ == b.ptr_; }
    friend bool operator==(const ComPtr& a, std::nullptr_t) { return a.ptr_ == nullptr; }

private:
    T* ptr_ = nullptr;
};

} // namespace Microsoft::WRL
