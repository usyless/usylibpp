#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <limits>
#include <memory>
#include <mutex>
#include <utility>
#include <vector>

namespace usylibpp {

class ByteBuffer;

/// Thread-safe pool of reusable large heap allocations (`uint8_t[]`) to avoid repeated
/// OS VirtualAlloc/VirtualFree + page-fault overhead on rapid-fire captures.
/// Always create via `ByteBufferPool::create()` (or `std::make_shared<ByteBufferPool>()`).
/// Call `trim()` during idle cleanup to release all cached memory back to the OS.
class ByteBufferPool final : public std::enable_shared_from_this<ByteBufferPool> {
public:
    static constexpr size_t DEFAULT_MIN_POOLED_BYTES = 1ull << 20u;  // 1 MiB
    static constexpr size_t DEFAULT_MAX_ENTRIES = 3u;
    static constexpr size_t DEFAULT_MAX_TOTAL_BYTES = 192ull << 20u; // 192 MiB

    explicit ByteBufferPool(size_t min_pooled_bytes = DEFAULT_MIN_POOLED_BYTES,
                            size_t max_entries = DEFAULT_MAX_ENTRIES,
                            size_t max_total_bytes = DEFAULT_MAX_TOTAL_BYTES) noexcept
        : min_pooled_bytes_{min_pooled_bytes},
          max_entries_{max_entries},
          max_total_bytes_{max_total_bytes} {}

    [[nodiscard]] static std::shared_ptr<ByteBufferPool> create(
        size_t min_pooled_bytes = DEFAULT_MIN_POOLED_BYTES,
        size_t max_entries = DEFAULT_MAX_ENTRIES,
        size_t max_total_bytes = DEFAULT_MAX_TOTAL_BYTES) {
        return std::make_shared<ByteBufferPool>(min_pooled_bytes, max_entries, max_total_bytes);
    }

    ByteBufferPool(const ByteBufferPool&) = delete;
    ByteBufferPool& operator=(const ByteBufferPool&) = delete;
    ByteBufferPool(ByteBufferPool&&) = delete;
    ByteBufferPool& operator=(ByteBufferPool&&) = delete;
    ~ByteBufferPool() = default;

    /// Acquires a non-zero-initialized `ByteBuffer` of `size` bytes, reusing a pooled allocation
    /// when a suitably sized one is available, and automatically returning it to this pool on destruction.
    [[nodiscard]] ByteBuffer acquire(size_t size);

    /// Drops all cached allocations immediately so memory returns to the allocator / OS.
    void trim() noexcept {
        std::vector<Entry> drop;
        {
            const std::scoped_lock lk{mx_};
            drop.swap(entries_);
            total_bytes_ = 0;
        }
    }

    [[nodiscard]] size_t cached_count() const noexcept {
        const std::scoped_lock lk{mx_};
        return entries_.size();
    }

    [[nodiscard]] size_t cached_bytes() const noexcept {
        const std::scoped_lock lk{mx_};
        return total_bytes_;
    }

private:
    friend class ByteBuffer;

    struct Entry {
        std::unique_ptr<uint8_t[]> ptr; // NOLINT(cppcoreguidelines-avoid-c-arrays,modernize-avoid-c-arrays)
        size_t cap = 0;
    };

    void recycle(std::unique_ptr<uint8_t[]> ptr, size_t cap) noexcept { // NOLINT(cppcoreguidelines-avoid-c-arrays,modernize-avoid-c-arrays)
        if (!ptr || cap < min_pooled_bytes_ || max_entries_ == 0u || cap > max_total_bytes_) return;
        std::unique_ptr<uint8_t[]> evicted; // NOLINT(cppcoreguidelines-avoid-c-arrays,modernize-avoid-c-arrays)
        {
            const std::scoped_lock lk{mx_};
            if (entries_.size() >= max_entries_ || total_bytes_ + cap > max_total_bytes_) {
                if (entries_.empty()) return;
                auto smallest = std::ranges::min_element(entries_, {}, &Entry::cap);
                if (smallest->cap >= cap || (total_bytes_ - smallest->cap + cap) > max_total_bytes_) {
                    return;
                }
                total_bytes_ -= smallest->cap;
                evicted = std::move(smallest->ptr);
                smallest->ptr = std::move(ptr);
                smallest->cap = cap;
                total_bytes_ += cap;
                return;
            }
            try {
                entries_.push_back(Entry{.ptr = std::move(ptr), .cap = cap});
                total_bytes_ += cap;
            } catch (...) {
                evicted = std::move(ptr);
            }
        }
    }

    Entry pop_best_fit(size_t min_bytes) noexcept {
        const std::scoped_lock lk{mx_};
        if (entries_.empty()) return {};
        const size_t max_acceptable = std::max(min_bytes * 2u, min_bytes + (8ull << 20u));
        size_t best_idx = entries_.size();
        size_t best_cap = std::numeric_limits<size_t>::max();
        for (size_t i = 0; i < entries_.size(); ++i) {
            const size_t c = entries_[i].cap;
            if (c >= min_bytes && c <= max_acceptable && c < best_cap) {
                best_cap = c;
                best_idx = i;
            }
        }
        if (best_idx == entries_.size()) return {};
        Entry out = std::move(entries_[best_idx]);
        total_bytes_ -= out.cap;
        entries_[best_idx] = std::move(entries_.back());
        entries_.pop_back();
        return out;
    }

    size_t min_pooled_bytes_;
    size_t max_entries_;
    size_t max_total_bytes_;
    mutable std::mutex mx_;
    std::vector<Entry> entries_;
    size_t total_bytes_ = 0;
};

/// Contiguous byte buffer allocated via `std::make_unique_for_overwrite<uint8_t[]>`,
/// skipping redundant zero-initialization (`memset` / OS page faults) before bulk writes.
/// Optionally recycles its storage back to a `ByteBufferPool` on destruction.
class ByteBuffer {
public:
    using value_type = uint8_t;
    using size_type = size_t;
    using difference_type = ptrdiff_t;
    using pointer = uint8_t*;
    using const_pointer = const uint8_t*;
    using iterator = uint8_t*;
    using const_iterator = const uint8_t*;

    ByteBuffer() noexcept = default;

    explicit ByteBuffer(size_t n) {
        resize_for_overwrite(n);
    }

    ByteBuffer(std::initializer_list<uint8_t> init) {
        if (init.size() > 0u) {
            assign(init.begin(), init.size());
        }
    }

    ByteBuffer(const ByteBuffer& other) {
        if (other.size_ > 0u) {
            data_ = std::make_unique_for_overwrite<uint8_t[]>(other.size_);
            std::memcpy(data_.get(), other.data_.get(), other.size_);
            size_ = other.size_;
            capacity_ = other.size_;
        }
    }

    ByteBuffer& operator=(const ByteBuffer& other) {
        if (this != &other) {
            assign(other.data(), other.size());
        }
        return *this;
    }

    ByteBuffer(ByteBuffer&& other) noexcept
        : data_{std::move(other.data_)},
          size_{std::exchange(other.size_, 0u)},
          capacity_{std::exchange(other.capacity_, 0u)},
          pool_{std::move(other.pool_)} {}

    ByteBuffer& operator=(ByteBuffer&& other) noexcept {
        if (this != &other) {
            release_storage();
            data_ = std::move(other.data_);
            size_ = std::exchange(other.size_, 0u);
            capacity_ = std::exchange(other.capacity_, 0u);
            pool_ = std::move(other.pool_);
        }
        return *this;
    }

    ~ByteBuffer() noexcept {
        release_storage();
    }

    /// Ensures capacity is at least `new_cap` bytes without changing `size()` or zero-initializing new capacity.
    void reserve(size_t new_cap) {
        if (new_cap <= capacity_) return;
        auto next = std::make_unique_for_overwrite<uint8_t[]>(new_cap);
        const size_t keep = size_;
        if (keep > 0u && data_) {
            std::memcpy(next.get(), data_.get(), keep);
        }
        release_storage();
        data_ = std::move(next);
        size_ = keep;
        capacity_ = new_cap;
    }

    /// Resizes to `n` bytes without zero-initializing new bytes and without preserving prior bytes on reallocation.
    void resize_for_overwrite(size_t n) {
        if (n <= capacity_) {
            size_ = n;
            return;
        }
        auto next = std::make_unique_for_overwrite<uint8_t[]>(n);
        release_storage();
        data_ = std::move(next);
        size_ = n;
        capacity_ = n;
    }

    /// Resizes to `n` bytes without zero-initializing newly added bytes, preserving `[0, min(old_size, n))`.
    void resize(size_t n) {
        if (n <= capacity_) {
            size_ = n;
            return;
        }
        auto next = std::make_unique_for_overwrite<uint8_t[]>(n);
        if (size_ > 0u && data_) {
            std::memcpy(next.get(), data_.get(), size_);
        }
        release_storage();
        data_ = std::move(next);
        size_ = n;
        capacity_ = n;
    }

    void assign(const uint8_t* src, size_t n) {
        resize_for_overwrite(n);
        if (n > 0u && src) {
            std::memcpy(data_.get(), src, n);
        }
    }

    void clear() noexcept {
        size_ = 0u;
    }

    void reset() noexcept {
        release_storage();
        pool_.reset();
    }

    /// Detaches this buffer from its originating `ByteBufferPool` so subsequent reallocations
    /// or destruction free storage directly instead of recycling mismatched intermediate buffers.
    void detach_pool() noexcept {
        pool_.reset();
    }

    [[nodiscard]] bool is_pooled() const noexcept {
        return !pool_.expired();
    }

    void shrink_to_fit() {
        if (size_ == 0u) {
            release_storage();
            return;
        }
        if (size_ == capacity_) return;
        const size_t keep = size_;
        auto next = std::make_unique_for_overwrite<uint8_t[]>(keep);
        std::memcpy(next.get(), data_.get(), keep);
        release_storage();
        data_ = std::move(next);
        size_ = keep;
        capacity_ = keep;
    }

    void swap(ByteBuffer& other) noexcept {
        std::swap(data_, other.data_);
        std::swap(size_, other.size_);
        std::swap(capacity_, other.capacity_);
        std::swap(pool_, other.pool_);
    }

    [[nodiscard]] uint8_t* data() noexcept { return data_.get(); }
    [[nodiscard]] const uint8_t* data() const noexcept { return data_.get(); }
    [[nodiscard]] size_t size() const noexcept { return size_; }
    [[nodiscard]] size_t capacity() const noexcept { return capacity_; }
    [[nodiscard]] bool empty() const noexcept { return size_ == 0u; }

    [[nodiscard]] uint8_t& operator[](size_t i) noexcept { return data_[i]; }
    [[nodiscard]] const uint8_t& operator[](size_t i) const noexcept { return data_[i]; }

    [[nodiscard]] uint8_t* begin() noexcept { return data_.get(); }
    [[nodiscard]] uint8_t* end() noexcept { return data_.get() + size_; }
    [[nodiscard]] const uint8_t* begin() const noexcept { return data_.get(); }
    [[nodiscard]] const uint8_t* end() const noexcept { return data_.get() + size_; }
    [[nodiscard]] const uint8_t* cbegin() const noexcept { return data_.get(); }
    [[nodiscard]] const uint8_t* cend() const noexcept { return data_.get() + size_; }

private:
    friend class ByteBufferPool;

    void release_storage() noexcept {
        if (data_) {
            if (const auto p = pool_.lock()) {
                p->recycle(std::move(data_), capacity_);
            }
            data_.reset();
        }
        size_ = 0u;
        capacity_ = 0u;
    }

    std::unique_ptr<uint8_t[]> data_; // NOLINT(cppcoreguidelines-avoid-c-arrays,modernize-avoid-c-arrays)
    size_t size_ = 0u;
    size_t capacity_ = 0u;
    std::weak_ptr<ByteBufferPool> pool_;
};

inline ByteBuffer ByteBufferPool::acquire(size_t size) {
    ByteBuffer out;
    if (size == 0u) return out;
    if (size >= min_pooled_bytes_) {
        out.pool_ = weak_from_this();
        if (auto e = pop_best_fit(size); e.ptr) {
            out.data_ = std::move(e.ptr);
            out.size_ = size;
            out.capacity_ = e.cap;
            return out;
        }
    }
    out.data_ = std::make_unique_for_overwrite<uint8_t[]>(size);
    out.size_ = size;
    out.capacity_ = size;
    return out;
}

} // namespace usylibpp
