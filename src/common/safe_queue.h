#pragma once
/**
 * @file safe_queue.h
 * @brief 线程安全阻塞队列（有界、可关闭）
 *
 * 用于流水线各阶段之间传递帧数据，支持：
 * - 有界阻塞（生产者满时等待消费者）
 * - 优雅关闭（shutdown 后唤醒所有等待线程）
 * - 超时 tryPop
 */

#include <queue>
#include <mutex>
#include <condition_variable>
#include <chrono>

template <typename T>
class SafeQueue {
public:
    explicit SafeQueue(size_t maxSize = 10)
        : m_max_size(maxSize), m_shutdown(false) {}

    // ---- 禁止拷贝 ----
    SafeQueue(const SafeQueue&) = delete;
    SafeQueue& operator=(const SafeQueue&) = delete;

    /** @brief 推入元素（队列满时阻塞） */
    void push(const T& item) {
        std::unique_lock<std::mutex> lock(m_mutex);
        m_cond.wait(lock, [this]() { return m_queue.size() < m_max_size || m_shutdown; });
        if (m_shutdown) return;
        m_queue.push(item);
        lock.unlock();
        m_cond.notify_one();
    }

    /** @brief 弹出元素（队列空时阻塞） */
    T pop() {
        std::unique_lock<std::mutex> lock(m_mutex);
        m_cond.wait(lock, [this]() { return !m_queue.empty() || m_shutdown; });
        if (m_shutdown && m_queue.empty()) return T{};
        T item = std::move(m_queue.front());
        m_queue.pop();
        lock.unlock();
        m_cond.notify_one();
        return item;
    }

    /** @brief 带超时的弹出（超时返回默认构造对象） */
    T tryPop(int timeoutMs) {
        std::unique_lock<std::mutex> lock(m_mutex);
        if (!m_cond.wait_for(lock, std::chrono::milliseconds(timeoutMs),
                             [this]() { return !m_queue.empty() || m_shutdown; }))
            return T{};
        if (m_shutdown && m_queue.empty()) return T{};
        T item = std::move(m_queue.front());
        m_queue.pop();
        lock.unlock();
        m_cond.notify_one();
        return item;
    }

    /** @brief 当前队列大小 */
    size_t size() {
        std::lock_guard<std::mutex> lock(m_mutex);
        return m_queue.size();
    }

    /** @brief 唤醒所有等待线程并标记关闭 */
    void shutdown() {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_shutdown = true;
        m_cond.notify_all();
    }

private:
    std::queue<T>           m_queue;
    std::mutex              m_mutex;
    std::condition_variable m_cond;
    size_t                  m_max_size;
    bool                    m_shutdown = false;
};
