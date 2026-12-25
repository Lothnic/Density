#pragma once
// Work that no frame can wait for. Every lane is one thread, so a task waits for the tasks of its own lane and no others.
// A task returns what is left to do on the main thread, and deliver() does it there. Only the main thread calls in here.
// Nothing of Godot, so that test_lanes.cpp can run it under the sanitizers.
#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace bridge {

class Lanes {
public:
    using Answer = std::function<void()>;  // empty: nothing to say
    using Task = std::function<Answer(const std::atomic<bool>& stop)>;  // must not throw

    // `first` is what every thread does before its tasks.
    explicit Lanes(int count, const std::function<void()>& first = {}) : lanes_(size_t(count)) {
        try {
            for (Lane& l : lanes_)
                l.thread = std::thread([this, &l, first] {
                    if (first) first();
                    run(l);
                });
        } catch (...) {
            close();
            throw;
        }
    }
    ~Lanes() { close(); }

    // A job: always done and always answered, in order. `ahead`: before the waiting ones that are not.
    void add(int lane, Task task, bool ahead = false) {
        Lane& l = lanes_[size_t(lane)];
        {
            std::lock_guard g(lock_);
            const auto at = ahead ? std::find_if(l.waiting.begin(), l.waiting.end(), [](const auto& q) { return !q->ahead; }) : l.waiting.end();
            l.waiting.insert(at, std::make_shared<Question>(std::string(), ++number_, ahead, std::move(task)));
        }
        l.wake.notify_one();
    }

    // A channel is a place that shows one picture: only its newest question counts, and it takes the place of one that
    // still waits. What becomes of the one being answered depends on `about`, which says what the picture is of:
    // - the same as before: it is finished and delivered. A slider asks faster than any answer comes, and would show
    //   nothing until it rests if every question made the one before it worthless.
    // - something else, or empty: it is told to stop, and its answer is never delivered.
    void ask(int lane, const std::string& channel, const std::string& about, Task task) {
        Lane& l = lanes_[size_t(lane)];
        {
            std::lock_guard g(lock_);
            auto q = std::make_shared<Question>(channel, ++number_, false, std::move(task));
            Channel& c = channels_[channel];
            if (about.empty() || about != c.about) {
                drop(channel);
                c.about = about, c.since = q->number;
            }
            c.last = q->number;
            // In its place, not at the end: channels that are all asked again and again keep taking turns.
            const auto old = std::find_if(l.waiting.begin(), l.waiting.end(), [&](const auto& w) { return w->channel == channel; });
            if (old == l.waiting.end()) l.waiting.push_back(std::move(q));
            else *old = std::move(q);
        }
        l.wake.notify_one();
    }
    void forget(const std::string& channel) {
        std::lock_guard g(lock_);
        drop(channel);
        channels_.erase(channel);
    }

    // Runs the answers that have come in, oldest first. They may call anything in here, close() too.
    void deliver() {
        std::vector<Arrived> now;
        {
            std::lock_guard g(lock_);
            now.swap(arrived_);
        }
        for (const Arrived& a : now) {
            {
                std::lock_guard g(lock_);
                if (closing_) return;
                if (!a.channel.empty()) {
                    const auto c = wanted(a.channel, a.number);  // an answer before this one may have changed that
                    if (c == channels_.end()) continue;
                    if (a.number == c->second.last) channels_.erase(c);
                }
            }
            a.answer();
        }
    }

    // Waits for the tasks that run, after telling them to stop. The waiting ones never happen; nothing more is delivered.
    void close() {
        {
            std::lock_guard g(lock_);
            closing_ = true;
            for (Lane& l : lanes_) {
                l.waiting.clear();
                if (l.running) l.running->stop = true;
            }
            arrived_.clear();
        }
        for (Lane& l : lanes_) l.wake.notify_one();
        for (Lane& l : lanes_)
            if (l.thread.joinable()) l.thread.join();
    }

private:
    struct Question {
        Question(std::string channel, uint64_t number, bool ahead, Task task)
            : channel(std::move(channel)), number(number), ahead(ahead), task(std::move(task)) {}
        const std::string channel;  // empty: a job
        const uint64_t number;
        const bool ahead;
        Task task;
        std::atomic<bool> stop{false};
    };
    struct Lane {
        std::deque<std::shared_ptr<Question>> waiting;
        std::shared_ptr<Question> running;
        std::condition_variable wake;
        std::thread thread;
    };
    struct Channel {  // with a question that is not answered yet
        std::string about;
        uint64_t since = 0, last = 0;  // the numbers of the first question whose answer is still wanted, and of the newest
    };
    struct Arrived {
        std::string channel;
        uint64_t number;
        Answer answer;
    };

    void run(Lane& l) {
        std::unique_lock g(lock_);
        for (;;) {
            l.wake.wait(g, [&] { return closing_ || !l.waiting.empty(); });
            if (closing_) return;
            l.running = std::move(l.waiting.front());
            l.waiting.pop_front();
            const std::shared_ptr<Question> q = l.running;
            g.unlock();
            Answer answer = q->task(q->stop);
            q->task = nullptr;  // what it holds goes here, not under the lock
            g.lock();
            l.running = nullptr;
            if (!answer || closing_) continue;
            if (!q->channel.empty()) {
                // Too late, and a newer answer may be here already, from another lane.
                if (wanted(q->channel, q->number) == channels_.end()) continue;
                // One picture a frame is enough for a channel.
                std::erase_if(arrived_, [&](const Arrived& a) { return a.channel == q->channel; });
            }
            arrived_.push_back({q->channel, q->number, std::move(answer)});
        }
    }
    // These two under lock_.
    std::map<std::string, Channel>::iterator wanted(const std::string& channel, uint64_t number) {
        const auto c = channels_.find(channel);
        return c != channels_.end() && number >= c->second.since ? c : channels_.end();
    }
    void drop(const std::string& channel) {
        for (Lane& l : lanes_) {
            std::erase_if(l.waiting, [&](const auto& q) { return q->channel == channel; });
            if (l.running && l.running->channel == channel) l.running->stop = true;
        }
        std::erase_if(arrived_, [&](const Arrived& a) { return a.channel == channel; });
    }

    std::mutex lock_;  // everything below
    std::vector<Lane> lanes_;
    std::map<std::string, Channel> channels_;
    std::vector<Arrived> arrived_;
    uint64_t number_ = 0;
    bool closing_ = false;
};

}  // namespace bridge
