#pragma once

#include <memory>
#include <utility>

namespace ext_client::utils {
  // Adopts one owned COM reference. Construct from QueryInterface/GetDevice results,
  // never from a borrowed engine pointer without first acquiring a reference.
  template<typename T> class com_ptr {
  public:
    com_ptr() noexcept = default;
    explicit com_ptr(T* ptr) noexcept : m_ptr(ptr) {}
    ~com_ptr() { reset(); }
    com_ptr(const com_ptr&) = delete;
    auto operator=(const com_ptr&) -> com_ptr& = delete;
    com_ptr(com_ptr&& other) noexcept : m_ptr(other.release()) {}
    auto operator=(com_ptr&& other) noexcept -> com_ptr& {
      if (this != std::addressof(other)) reset(other.release());
      return *this;
    }
    auto get() const noexcept -> T* { return m_ptr; }
    auto operator->() const noexcept -> T* { return m_ptr; }
    operator T*() const noexcept { return m_ptr; }
    auto put() noexcept -> T** {
      reset();
      return &m_ptr;
    }
    auto reset(T* ptr = nullptr) noexcept -> void {
      auto* previous = std::exchange(m_ptr, ptr);
      if (previous) previous->Release();
    }
    auto release() noexcept -> T* { return std::exchange(m_ptr, nullptr); }
  private:
    T* m_ptr = nullptr;
  };
} // namespace ext_client::utils
