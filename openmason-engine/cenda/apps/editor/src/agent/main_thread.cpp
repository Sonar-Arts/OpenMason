#include "agent/main_thread.hpp"

#include <stdexcept>

namespace mason::editor::agent {

void MainThread::pump() {
    std::unique_lock lock(mutex_);
    // Only what waits now: one tool after the other must not hold a frame for ever.
    for (std::size_t left = jobs_.size(); left > 0 && !jobs_.empty(); --left) {
        const std::shared_ptr<Job> job = std::move(jobs_.front());
        jobs_.pop_front();
        if (job->state != Job::waiting) continue;
        job->state = Job::running;
        lock.unlock();
        std::exception_ptr error;
        try {
            job->what();
        } catch (...) {
            error = std::current_exception();
        }
        lock.lock();
        job->error = error;
        job->state = Job::done;
        changed_.notify_all();
    }
}

void MainThread::close() {
    const std::lock_guard lock(mutex_);
    closed_ = true;
    for (const auto& job : jobs_) job->state = Job::dropped;
    jobs_.clear();
    changed_.notify_all();
}

void MainThread::wait_for(std::function<void()> what, std::chrono::milliseconds patience) {
    const auto job = std::make_shared<Job>();
    job->what = std::move(what);
    std::unique_lock lock(mutex_);
    if (closed_) throw std::runtime_error("Open Mason is closing");
    jobs_.push_back(job);
    if (!changed_.wait_for(lock, patience, [&] { return job->state != Job::waiting; })) {
        job->state = Job::dropped;
        throw std::runtime_error("Operation timed out on main thread");
    }
    changed_.wait(lock, [&] { return job->state != Job::running; });
    if (job->state == Job::dropped) throw std::runtime_error("Open Mason is closing");
    if (job->error) std::rethrow_exception(job->error);
}

}  // namespace mason::editor::agent
