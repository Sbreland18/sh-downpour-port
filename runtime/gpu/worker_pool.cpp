#include "worker_pool.h"

#include "host_os.h"

void WorkerPool::Work()
{
    if (m_priority < 0)
        HostOs::LowerCurrentThreadPriority();
    for (;;)
    {
        std::function<void()> job;
        {
            std::unique_lock lock(m_mutex);
            m_cv.wait(lock, [this] { return m_stop || !m_jobs.empty(); });
            if (m_stop)
                return;
            job = std::move(m_jobs.front());
            m_jobs.pop_front();
        }
        job();
    }
}
