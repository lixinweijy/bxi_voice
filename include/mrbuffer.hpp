/*** 
 * @Author: konodoki 1326898804@qq.com
 * @Date: 2026-03-07 18:05:56
 * @LastEditors: konodoki 1326898804@qq.com
 * @LastEditTime: 2026-03-07 19:09:43
 * @FilePath: /awsome_doubao2/include/mrbuffer.hpp
 * @Description: 
 * @
 * @Copyright (c) 2026 by konodoki, All Rights Reserved. 
 */
#pragma once

#include <sys/mman.h>
#include <sys/ipc.h>
#include <sys/shm.h>
#include <unistd.h>
#include <cstring>
#include <stdexcept>
#include <cstdint>
#include <string>
#include <algorithm>
#include <type_traits>
#include <new>       // placement new
#include <utility>   // std::move, std::forward

/**
 * MagicRingBuffer<T> - 类型化的无折叠环形缓冲区
 *
 * 模板参数 T 的约束：
 *   - trivially copyable 类型（int, float, POD 结构体等）：直接 memcpy，零开销
 *   - 非 trivial 类型（std::string 等）：使用 placement new 构造、显式析构，
 *     但此时 T 必须可移动或可拷贝构造
 *
 * 容量：缓冲区最多存储 (2^order × PAGE_SIZE / sizeof(T)) - 1 个元素
 *       （保留 1 个槽用于区分满/空状态）
 *
 * 底层映射：shmat 双重虚拟内存映射，跨越末尾的读写无需手动折叠。
 * 线程安全：不安全，并发访问请在外部加锁。
 */
template<typename T>
class MagicRingBuffer {
    static_assert(std::is_trivially_destructible<T>::value ||
                  std::is_move_constructible<T>::value ||
                  std::is_copy_constructible<T>::value,
                  "T must be trivially destructible, or move/copy constructible");

public:
    using value_type = T;

    // ------------------------------------------------------------------ //
    //  构造 / 析构
    // ------------------------------------------------------------------ //

    /**
     * @param order  物理内存大小 = PAGE_SIZE × 2^order
     *               实际可存元素数 ≈ (PAGE_SIZE × 2^order) / sizeof(T) - 1
     */
    explicit MagicRingBuffer(unsigned int order = 0) {
        const size_t page = static_cast<size_t>(::sysconf(_SC_PAGESIZE));
        byte_size_ = (1UL << order) * page;
        // 确保至少能放下 2 个元素
        if (byte_size_ < sizeof(T) * 2)
            throw std::invalid_argument(
                "MagicRingBuffer: order too small for sizeof(T)="
                + std::to_string(sizeof(T)));
        cap_ = byte_size_ / sizeof(T); // 以元素数计的总槽数
        init();
    }

    ~MagicRingBuffer() noexcept {
        // 析构所有残留元素（仅对非 trivial 类型有意义）
        if (vaddr_) {
            if constexpr (!std::is_trivially_destructible<T>::value) {
                size_t n = readable();
                for (size_t i = 0; i < n; ++i)
                    slot(tail_ + i)->~T();
            }
            cleanup();
        }
    }

    MagicRingBuffer(const MagicRingBuffer &) = delete;
    MagicRingBuffer &operator=(const MagicRingBuffer &) = delete;

    MagicRingBuffer(MagicRingBuffer &&o) noexcept
        : vaddr_(o.vaddr_), byte_size_(o.byte_size_),
          cap_(o.cap_), head_(o.head_), tail_(o.tail_)
    { o.vaddr_ = nullptr; o.byte_size_ = o.cap_ = o.head_ = o.tail_ = 0; }

    MagicRingBuffer &operator=(MagicRingBuffer &&o) noexcept {
        if (this != &o) {
            this->~MagicRingBuffer();
            vaddr_     = o.vaddr_;     byte_size_ = o.byte_size_;
            cap_       = o.cap_;       head_      = o.head_;
            tail_      = o.tail_;
            o.vaddr_ = nullptr;
            o.byte_size_ = o.cap_ = o.head_ = o.tail_ = 0;
        }
        return *this;
    }

    // ------------------------------------------------------------------ //
    //  容量查询（以元素数为单位）
    // ------------------------------------------------------------------ //

    /// 缓冲区总槽数（可存的最大元素数 + 1，其中 1 槽用于区分满/空）
    size_t capacity() const noexcept { return cap_ - 1; }

    /// 当前已存元素数
    size_t readable() const noexcept {
        return (cap_ - tail_ + head_) % cap_;
    }

    /// 当前还能再存多少个元素
    size_t writable() const noexcept {
        return (cap_ - head_ + tail_ - 1UL) % cap_;
    }

    bool empty() const noexcept { return head_ == tail_; }
    bool full()  const noexcept { return writable() == 0; }

    // ------------------------------------------------------------------ //
    //  写入：push_back / try_push
    // ------------------------------------------------------------------ //

    /// 拷贝写入一个元素，空间不足抛 std::overflow_error
    void push(const T &value) {
        if (full())
            throw std::overflow_error("MagicRingBuffer::push: buffer full");
        emplace_at(head_, value);
        head_ = next(head_);
    }

    /// 移动写入一个元素，空间不足抛 std::overflow_error
    void push(T &&value) {
        if (full())
            throw std::overflow_error("MagicRingBuffer::push: buffer full");
        emplace_at(head_, std::move(value));
        head_ = next(head_);
    }

    /// 原地构造写入，空间不足抛 std::overflow_error
    template<typename... Args>
    void emplace(Args &&...args) {
        if (full())
            throw std::overflow_error("MagicRingBuffer::emplace: buffer full");
        new (slot(head_)) T(std::forward<Args>(args)...);
        head_ = next(head_);
    }

    /// 尝试写入，成功返回 true，满了返回 false（不抛异常）
    bool try_push(const T &value) noexcept(std::is_nothrow_copy_constructible<T>::value) {
        if (full()) return false;
        emplace_at(head_, value);
        head_ = next(head_);
        return true;
    }

    bool try_push(T &&value) noexcept(std::is_nothrow_move_constructible<T>::value) {
        if (full()) return false;
        emplace_at(head_, std::move(value));
        head_ = next(head_);
        return true;
    }

    // ------------------------------------------------------------------ //
    //  读取：pop / peek
    // ------------------------------------------------------------------ //

    /// 读取并移除队首元素，空则抛 std::underflow_error
    T pop() {
        if (empty())
            throw std::underflow_error("MagicRingBuffer::pop: buffer empty");
        T value = std::move(*slot(tail_));
        destroy_at(tail_);
        tail_ = next(tail_);
        return value;
    }

    /// 读取队首但不移除，空则抛 std::underflow_error
    const T &front() const {
        if (empty())
            throw std::underflow_error("MagicRingBuffer::front: buffer empty");
        return *slot(tail_);
    }

    T &front() {
        if (empty())
            throw std::underflow_error("MagicRingBuffer::front: buffer empty");
        return *slot(tail_);
    }

    /// 读取队尾（最后写入的）元素，不移除
    const T &back() const {
        if (empty())
            throw std::underflow_error("MagicRingBuffer::back: buffer empty");
        return *slot((head_ + cap_ - 1) % cap_);
    }

    /// 尝试读取，成功返回 true，空返回 false（不抛异常）
    bool try_pop(T &out) noexcept(std::is_nothrow_move_assignable<T>::value) {
        if (empty()) return false;
        out = std::move(*slot(tail_));
        destroy_at(tail_);
        tail_ = next(tail_);
        return true;
    }

    // ------------------------------------------------------------------ //
    //  批量读写（仅对 trivially copyable 类型开放，保证高效）
    // ------------------------------------------------------------------ //

    /// 批量写入 count 个元素（需要 T 是 trivially copyable）
    void write(const T *data, size_t count) {
        static_assert(std::is_trivially_copyable<T>::value,
                      "bulk write requires trivially copyable T");
        if (count > writable())
            throw std::overflow_error(
                "write: need " + std::to_string(count)
                + ", avail " + std::to_string(writable()));
        // 得益于镜像映射，即使跨越 cap_ 边界也是连续内存
        std::memcpy(slot(head_), data, count * sizeof(T));
        head_ = (head_ + count) % cap_;
    }

    /// 批量读取 count 个元素（需要 T 是 trivially copyable）
    void read(T *dest, size_t count) {
        static_assert(std::is_trivially_copyable<T>::value,
                      "bulk read requires trivially copyable T");
        if (count > readable())
            throw std::underflow_error(
                "read: need " + std::to_string(count)
                + ", avail " + std::to_string(readable()));
        std::memcpy(dest, slot(tail_), count * sizeof(T));
        tail_ = (tail_ + count) % cap_;
    }

    /// 尽力批量写入，返回实际写入数（不抛异常）
    size_t write_some(const T *data, size_t count) noexcept {
        static_assert(std::is_trivially_copyable<T>::value,
                      "bulk write_some requires trivially copyable T");
        count = std::min(count, writable());
        if (count == 0) return 0;
        std::memcpy(slot(head_), data, count * sizeof(T));
        head_ = (head_ + count) % cap_;
        return count;
    }

    /// 尽力批量读取，返回实际读取数（不抛异常）
    size_t read_some(T *dest, size_t count) noexcept {
        static_assert(std::is_trivially_copyable<T>::value,
                      "bulk read_some requires trivially copyable T");
        count = std::min(count, readable());
        if (count == 0) return 0;
        std::memcpy(dest, slot(tail_), count * sizeof(T));
        tail_ = (tail_ + count) % cap_;
        return count;
    }

    // ------------------------------------------------------------------ //
    //  零拷贝接口：give / take
    // ------------------------------------------------------------------ //

    /// 返回当前写入位置的指针，可直接写入最多 writable() 个元素
    T *write_ptr() noexcept { return slot(head_); }

    /// 提交 n 个元素（调用方已向 write_ptr() 写入完毕）
    size_t give(size_t n) noexcept {
        n = std::min(n, writable());
        head_ = (head_ + n) % cap_;
        return n;
    }

    /// 返回当前读取位置的指针，可直接读取最多 readable() 个元素
    const T *read_ptr() const noexcept { return slot(tail_); }

    /// 消费 n 个元素（调用方已从 read_ptr() 读取完毕）
    size_t take(size_t n) noexcept {
        n = std::min(n, readable());
        if constexpr (!std::is_trivially_destructible<T>::value) {
            for (size_t i = 0; i < n; ++i)
                destroy_at((tail_ + i) % cap_);
        }
        tail_ = (tail_ + n) % cap_;
        return n;
    }

    // ------------------------------------------------------------------ //
    //  其他
    // ------------------------------------------------------------------ //

    void reset() noexcept {
        if constexpr (!std::is_trivially_destructible<T>::value) {
            size_t n = readable();
            for (size_t i = 0; i < n; ++i)
                destroy_at((tail_ + i) % cap_);
        }
        head_ = tail_ = 0;
    }

    void discard(size_t n) {
        if (n > readable())
            throw std::underflow_error("discard: not enough elements");
        take(n);
    }

private:
    // ------------------------------------------------------------------ //
    //  内部工具
    // ------------------------------------------------------------------ //

    /// 返回第 idx 槽的类型化指针（利用镜像映射，idx 可超过 cap_ - 1）
    T *slot(size_t idx) noexcept {
        return reinterpret_cast<T *>(vaddr_) + idx;
    }
    const T *slot(size_t idx) const noexcept {
        return reinterpret_cast<const T *>(vaddr_) + idx;
    }

    size_t next(size_t idx) const noexcept { return (idx + 1) % cap_; }

    template<typename U>
    void emplace_at(size_t idx, U &&value) {
        if constexpr (std::is_trivially_copyable<T>::value) {
            *slot(idx) = std::forward<U>(value);
        } else {
            new (slot(idx)) T(std::forward<U>(value));
        }
    }

    void destroy_at(size_t idx) noexcept {
        if constexpr (!std::is_trivially_destructible<T>::value)
            slot(idx)->~T();
    }

    // ------------------------------------------------------------------ //
    //  shmat 双重映射（同上一版本）
    // ------------------------------------------------------------------ //
    void init() {
        int shm_id = ::shmget(IPC_PRIVATE, byte_size_, IPC_CREAT | 0700);
        if (shm_id < 0)
            throw std::runtime_error(
                std::string("shmget failed: ") + std::strerror(errno));

        void *placeholder = ::mmap(nullptr, byte_size_ << 1,
                                   PROT_READ | PROT_WRITE,
                                   MAP_ANONYMOUS | MAP_SHARED, -1, 0);
        if (placeholder == MAP_FAILED) {
            ::shmctl(shm_id, IPC_RMID, nullptr);
            throw std::runtime_error(
                std::string("mmap failed: ") + std::strerror(errno));
        }
        vaddr_ = static_cast<uint8_t *>(placeholder);
        ::munmap(vaddr_, byte_size_ << 1);

        if (::shmat(shm_id, vaddr_, 0) != vaddr_) {
            ::shmctl(shm_id, IPC_RMID, nullptr);
            throw std::runtime_error(
                std::string("shmat (1st) failed: ") + std::strerror(errno));
        }
        if (::shmat(shm_id, vaddr_ + byte_size_, 0) != vaddr_ + byte_size_) {
            ::shmdt(vaddr_);
            ::shmctl(shm_id, IPC_RMID, nullptr);
            throw std::runtime_error(
                std::string("shmat (2nd) failed: ") + std::strerror(errno));
        }
        if (::shmctl(shm_id, IPC_RMID, nullptr) < 0) {
            ::shmdt(vaddr_ + byte_size_);
            ::shmdt(vaddr_);
            throw std::runtime_error(
                std::string("shmctl IPC_RMID failed: ") + std::strerror(errno));
        }
        head_ = tail_ = 0;
    }

    void cleanup() noexcept {
        if (vaddr_) {
            ::shmdt(vaddr_ + byte_size_);
            ::shmdt(vaddr_);
            vaddr_ = nullptr;
        }
    }

    // ------------------------------------------------------------------ //
    //  成员变量
    // ------------------------------------------------------------------ //
    uint8_t *vaddr_     = nullptr;
    size_t   byte_size_ = 0;  ///< 物理内存字节数
    size_t   cap_       = 0;  ///< 总槽数（= byte_size_ / sizeof(T)）
    size_t   head_      = 0;  ///< 写指针（以元素为单位）
    size_t   tail_      = 0;  ///< 读指针（以元素为单位）
};