#ifndef THREADPOOL_H
#define THREADPOOL_H

#include <vector>           // 存储线程
#include <thread>           // std::thread
#include <atomic>           // 原子变量，控制运行状态
#include <functional>       // std::function，任务函数
#include <queue>
#include <mutex>
#include <condition_variable>


// 任务类型：一个可调用的函数对象
// 格式：void task()，没有参数，没有返回值
using Task = std::function<void()>;

// 线程池类
class ThreadPool {
public:
    // 构造函数：创建 threadCount 个工作线程
    explicit ThreadPool(size_t threadCount);
    
    // 析构函数：停止所有线程，等待它们结束
    ~ThreadPool();
    
    // 添加任务到队列（由生产者调用）
    // task: 要执行的任务函数
    void addTask(const Task& task);
    
    // 停止线程池（不再接受新任务，等待已有任务完成）
    void stop();
    
    // 获取当前待处理任务数量
    size_t getPendingTaskCount() const;
    
private:
    // 工作线程的主函数
    void workerFunc();
    
    // 从任务队列中取出一个任务（阻塞等待）
    Task waitForTask();
    
    // 任务队列（用 std::queue + mutex 实现，简单可靠）
    // 注意：这里用 mutex 而不是无锁队列，因为线程池是多生产者多消费者
    // 但我们的场景：生产者只有 epoll 线程，消费者是多个工作线程
    std::queue<Task> tasks_;
    mutable std::mutex mutex_;           // 保护 tasks_
    std::condition_variable cond_;       // 条件变量，用于线程等待/唤醒
    
    std::vector<std::thread> workers_;   // 工作线程列表
    std::atomic<bool> running_;          // 是否运行中
};

#endif