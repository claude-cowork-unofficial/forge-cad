// A small thread pool for tight solver loops: run(n, fn) splits 0..n into one range per thread.
#pragma once
#include <algorithm>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

class Pool {
 public:
  explicit Pool(int n = 0) {
    if (n <= 0) n = std::max(1, int(std::thread::hardware_concurrency()));
    n = std::min(n, 32);
    count_ = n;
    for (int i = 1; i < n; i++) th_.emplace_back([this, i]() { loop(i); });
  }
  ~Pool() {
    { std::lock_guard<std::mutex> l(m_); quit_ = true; gen_++; }
    cv_.notify_all();
    for (auto& t : th_) t.join();
  }
  int threads() const { return count_; }
  // fn(begin, end, thread)
  void run(long n, const std::function<void(long, long, int)>& fn) {
    if (count_ == 1 || n < count_) { fn(0, n, 0); return; }
    { std::lock_guard<std::mutex> l(m_); fn_ = &fn; n_ = n; left_ = count_ - 1; gen_++; }
    cv_.notify_all();
    fn(0, n / count_, 0);
    std::unique_lock<std::mutex> l(m_);
    done_.wait(l, [this]() { return left_ == 0; });
    fn_ = nullptr;
  }

 private:
  void loop(int id) {
    unsigned seen = 0;
    for (;;) {
      const std::function<void(long, long, int)>* fn;
      long n;
      {
        std::unique_lock<std::mutex> l(m_);
        cv_.wait(l, [&]() { return gen_ != seen; });
        seen = gen_;
        if (quit_) return;
        fn = fn_;
        n = n_;
      }
      if (fn) (*fn)(n * id / count_, n * (id + 1) / count_, id);
      { std::lock_guard<std::mutex> l(m_); left_--; }
      done_.notify_one();
    }
  }
  int count_ = 1;
  std::vector<std::thread> th_;
  std::mutex m_;
  std::condition_variable cv_, done_;
  const std::function<void(long, long, int)>* fn_ = nullptr;
  long n_ = 0;
  int left_ = 0;
  unsigned gen_ = 0;
  bool quit_ = false;
};
