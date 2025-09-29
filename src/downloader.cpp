#include "downloader.h"
#include "logger.h"
#include "http_client.h"
#include "utils.h"
#include <thread>
#include <mutex>
#include <condition_variable>
#include <queue>

class TaskQueue {
public:
    explicit TaskQueue(std::vector<std::string> urls) {
        for (auto& u: urls) q.push(std::move(u));
    }
    bool pop(std::string& out) {
        std::unique_lock<std::mutex> lk(m);
        cv.wait(lk, [&]{ return done || !q.empty(); });
        if (q.empty()) return false;
        out = std::move(q.front()); q.pop();
        return true;
    }
    void set_done() {
        std::lock_guard<std::mutex> lk(m);
        done = true;
        cv.notify_all();
    }
    void notify() { cv.notify_all(); }

private:
    std::queue<std::string> q;
    std::mutex m;
    std::condition_variable cv;
    bool done = false;
};

void run_downloads(const std::vector<std::string>& urls,
                   const std::string& out_dir,
                   int concurrency)
{
    if (!utils::ensure_directory(out_dir)) {
        logger::error("Не удалось создать выходную директорию: " + out_dir);
        return;
    }

    TaskQueue tq(urls);
    std::vector<std::thread> workers;
    int n = std::max(1, concurrency);

    for (int i = 0; i < n; ++i) {
        workers.emplace_back([&]{
            std::string url;
            while (tq.pop(url)) {
                logger::info("Начало загрузки: " + url);
                auto res = download_to_file(url, out_dir);
                if (res.status_code != 200) {
                    if (res.status_code != 0) {
                        logger::error("HTTP " + std::to_string(res.status_code) + " для URL: " + url);
                    } else {
                        logger::error("Ошибка загрузки: " + url + " (" + res.error + ")");
                    }
                } else {
                    logger::info("Окончание загрузки: " + url + " -> " + res.filename_used);
                }
            }
        });
    }

    tq.set_done();
    for (auto& th : workers) th.join();
}
