#ifndef NORTHBOUND_MANAGER_H
#define NORTHBOUND_MANAGER_H

#include <string>
#include <atomic>
#include <thread>
#include <mutex>
#include <queue>
#include <vector>
#include <cstdint>
#include <sqlite3.h>

// 指数退避重连器
class ExponentialBackoff {
public:
    ExponentialBackoff(int base = 1, int max = 30);
    int getNextInterval();
    void reset();
private:
    int current_;
    int max_;
};

// 北向管理器（带 SQLite 环形缓存）
class NorthboundManager {
public:
    NorthboundManager();
    ~NorthboundManager();

    bool init(const std::string& serverIp, int serverPort);
    void reportData(const std::vector<uint8_t>& data);
    void start();
    void stop();
    bool isRunning() const { return running_.load(); }

private:
    // 核心工作线程
    void workerLoop();
    // 落库刷盘线程：批量事务写入 SQLite（替代逐帧 autocommit INSERT）
    void flushLoop();
    void flushQueueToDb();

    // TCP 连接管理
    bool connectToServer();
    bool sendDataToServer(const std::vector<uint8_t>& data);  // 注意：返回 void，之前是 bool，保持一致
    void disconnect();
    bool isConnected() const;

    // SQLite 缓存操作
    bool initDatabase();
    void cacheData(const std::vector<uint8_t>& data);         // 入内存队列，立即返回（不碰磁盘）
    int getCacheCount();
    void fetchAndSendCachedData();                            // 返回 void
    void deleteSentData(int64_t id);                          // 返回 void

private:
    std::string serverIp_;
    int serverPort_;
    int socketFd_;
    int maxCacheRows_;

    std::atomic<bool> running_;
    std::thread workerThread_;
    std::atomic<bool> needReconnect_;

    // 内存队列（上报数据先入队，由落库线程批量写入，避免每条帧一次磁盘 fsync）
    std::queue<std::vector<uint8_t>> sendQueue_;
    mutable std::mutex sendMutex_;
    std::thread flushThread_;

    // SQLite 相关
    sqlite3* db_;
    mutable std::mutex dbMutex_;

    // 退避重连
    ExponentialBackoff backoff_;
};

#endif