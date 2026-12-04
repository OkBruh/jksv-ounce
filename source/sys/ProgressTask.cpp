#include "sys/ProgressTask.hpp"

#include "logging/logger.hpp"

//                      ---- Construction ----

sys::ProgressTask::ProgressTask(sys::threadpool::JobFunction function, sys::ProgressTask::TaskData taskData)
    : Task()
{
    taskData->task = this;
    threadpool::push_job(function, taskData);
}

//                      ---- Public functions ----

void sys::ProgressTask::reset(double goal) noexcept
{
    m_current.store(0.0, std::memory_order_relaxed);
    m_goal.store(goal, std::memory_order_relaxed);
}

void sys::ProgressTask::update_current(double current) noexcept { m_current.store(current, std::memory_order_relaxed); }

void sys::ProgressTask::increase_current(double amount) noexcept
{
    double current = m_current.load(std::memory_order_relaxed);
    while (!m_current.compare_exchange_weak(current, current + amount, std::memory_order_relaxed)) {}
}

double sys::ProgressTask::get_goal() const noexcept { return m_goal.load(std::memory_order_relaxed); }

double sys::ProgressTask::get_progress() const noexcept
{
    // Reminder: Never divide by zero. It ends badly every time!
    const double goal = m_goal.load(std::memory_order_relaxed);
    if (goal <= 0.0) { return 0.0; }
    const double progress = m_current.load(std::memory_order_relaxed) / goal;
    if (progress < 0.0) { return 0.0; }
    if (progress > 1.0) { return 1.0; }
    return progress;
}
