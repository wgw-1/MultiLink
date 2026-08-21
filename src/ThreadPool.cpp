#include "ThreadPool.h"
#include <iostream>

// ==================== 构造函数 ====================
// 目的：创建 threadCount 个工作线程，并立即开始运行
// 参数：threadCount 线程数量（建议 CPU 核心数 * 2）
ThreadPool::ThreadPool(size_t threadCount)
    : running_(true) {                     // 初始状态：运行中
    
    // 创建 threadCount 个工作线程
    for (size_t i = 0; i < threadCount; i++) {
        // std::thread 的第一个参数是成员函数指针
        // 第二个参数是 this 指针（告诉函数在哪个对象上执行）
        workers_.emplace_back(&ThreadPool::workerFunc, this);
    }
    
    std::cout << "ThreadPool: 创建了 " << threadCount << " 个工作线程" << std::endl;
}

// ==================== 析构函数 ====================
// 目的：停止线程池，等待所有线程结束
ThreadPool::~ThreadPool() {
    stop();  // 先停止
}

// ==================== 停止线程池 ====================
// 目的：不再接受新任务，等待已有任务完成后，所有线程退出
void ThreadPool::stop() {
    if (!running_.load()) {
        return;  // 已经停止过了
    }
    
    // 1. 设置运行标志为 false（工作线程会检查这个标志）
    running_.store(false);
    
    // 2. 唤醒所有正在等待的线程（让它们检查 running_ 标志并退出）
    cond_.notify_all();
    
    // 3. 等待所有工作线程结束
    for (auto& worker : workers_) {
        if (worker.joinable()) {
            worker.join();  // 阻塞等待线程结束
        }
    }
    
    std::cout << "ThreadPool: 所有线程已停止" << std::endl;
}

// ==================== 添加任务 ====================
// 目的：把任务放入队列，唤醒一个等待的线程
// 参数：task 要执行的任务函数
// void ThreadPool::addTask(const Task& task) {
//     if (!running_.load()) {
//         std::cerr << "ThreadPool: 线程池已停止，拒绝添加任务" << std::endl;
//         return;
//     }
    
//     {
//         // 加锁保护任务队列
//         std::lock_guard<std::mutex> lock(mutex_);
//         tasks_.push(task);
//     }
    
//     // 唤醒一个正在等待的线程
//     cond_.notify_one();
// }

void ThreadPool::addTask(const Task& task){
    if(!running_.load()){std::cerr<<"线程池已停止，拒绝添加任务"<<std::endl;
    return;}
    {
        std::lock_guard<std::mutex> lock(mutex_);
        tasks_.push(task);
    }
    cond_.notify_one();
    
}



// ==================== 工作线程主函数 ====================
// 目的：循环取任务并执行，直到线程池停止
void ThreadPool::workerFunc() {
    while (running_.load() || !tasks_.empty()) {
        // 等待并取一个任务（阻塞）
        Task task = waitForTask();
        
        if (task) {
            // 执行任务
            task();
        }
    }
}

// ==================== 等待并取任务 ====================
// 目的：如果队列有任务，立即取出；如果没有，阻塞等待
// 返回值：一个任务函数（可能为空）
// Task ThreadPool::waitForTask() {
//     std::unique_lock<std::mutex> lock(mutex_);  // 加锁
    
//     // 等待条件：队列不为空 或者 线程池停止
//     // lambda 返回值 true 时停止等待
//     cond_.wait(lock, [this]() {
//         return !tasks_.empty() || !running_.load();
//     });
    
//     Task task;
    
//     // 如果队列不为空，取出一个任务
//     if (!tasks_.empty()) {
//         task = tasks_.front();
//         tasks_.pop();
//     }
    
//     return task;  // 可能为空（如果线程池停止且队列为空）
// }

Task ThreadPool::waitForTask(){
    std::unique_lock<std::mutex> lock(mutex_);
    cond_.wait(lock,[this]{
        return !running_.load()||!tasks_.empty();
    });
    Task task;
    if(!tasks_.empty()){
        task = tasks_.front();
        tasks_.pop();
    }
    return task;

}

// ==================== 获取待处理任务数量 ====================
size_t ThreadPool::getPendingTaskCount() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return tasks_.size();
}