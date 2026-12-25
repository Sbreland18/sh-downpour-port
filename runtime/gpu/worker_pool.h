#pragma once
// A few background threads that run queued jobs in order (the command processor compiles
// shaders ahead of their draws on them). Jobs still queued when the pool is destroyed are
// dropped; running ones finish first.

#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

class WorkerPool
{
public:
    // priority < 0: the workers run one step below normal priority.
    explicit WorkerPool(unsigned threads, int priority = 0) : m_priority(priority)
    {
        for (unsigned i = 0; i < threads; i++)
            m_threads.emplace_back([this] { Work(); });
    }
    ~WorkerPool()
    {
        {
            std::lock_guard lock(m_mutex);
            m_stop = true;
            m_jobs.clear();
        }
        m_cv.notify_all();
        for (std::thread& t : m_threads)
            t.join();
    }
    WorkerPool(const WorkerPool&) = delete;
    WorkerPool& operator=(const WorkerPool&) = delete;

    void Push(std::function<void()> job)
    {
        {
            std::lock_guard lock(m_mutex);
            m_jobs.push_back(std::move(job));
        }
        m_cv.notify_one();
    }

private:
    void Work();

    int m_priority;
    std::mutex m_mutex;
    std::condition_variable m_cv;
    std::deque<std::function<void()>> m_jobs;
    bool m_stop = false;
    std::vector<std::thread> m_threads;
};
