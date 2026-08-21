#include "NorthboundManager.h"
#include <iostream>
#include <cstring>
#include <unistd.h>
#include <fcntl.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <sys/select.h>
#include <errno.h>
#include <chrono>
#include <thread>
#include <cstdlib>   // getenv

// ========== ExponentialBackoff ==========
ExponentialBackoff::ExponentialBackoff(int base, int max) : current_(base), max_(max) {}
int ExponentialBackoff::getNextInterval() {
    int ret = current_;
    current_ = std::min(current_ * 2, max_);
    return ret;
}
void ExponentialBackoff::reset() { current_ = 1; }

// ========== NorthboundManager ==========
NorthboundManager::NorthboundManager()
    : serverPort_(0), socketFd_(-1), maxCacheRows_(100000), running_(false), db_(nullptr) {}

NorthboundManager::~NorthboundManager() { stop(); }

bool NorthboundManager::init(const std::string& serverIp, int serverPort) {
    serverIp_ = serverIp;
    serverPort_ = serverPort;
    return initDatabase();
}

void NorthboundManager::start() {
    if (running_.load()) return;
    running_.store(true);
    workerThread_ = std::thread(&NorthboundManager::workerLoop, this);
    flushThread_  = std::thread(&NorthboundManager::flushLoop, this);
    std::cout << "[Northbound] 工作线程已启动" << std::endl;
}

void NorthboundManager::stop() {
    if (!running_.load()) return;
    running_.store(false);
    disconnect();
    if (flushThread_.joinable()) {
        flushThread_.join();          // 等待落库线程结束
    }
    flushQueueToDb();                 // 停止前把内存队列剩余数据落库
    if (workerThread_.joinable()) workerThread_.join();
    if (db_) {
        sqlite3_close(db_);
        db_ = nullptr;
    }
    std::cout << "[Northbound] 工作线程已停止" << std::endl;
}

// ========== SQLite 初始化 ==========
bool NorthboundManager::initDatabase() {
    std::lock_guard<std::mutex> lock(dbMutex_);
    int rc = sqlite3_open("northbound_cache.db", &db_);
    if (rc != SQLITE_OK) {
        std::cerr << "[Northbound] 打开数据库失败: " << sqlite3_errmsg(db_) << std::endl;
        return false;
    }

    const char* createSql = R"(
        CREATE TABLE IF NOT EXISTS cache (
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            timestamp INTEGER NOT NULL,
            data BLOB NOT NULL
        );
        CREATE INDEX IF NOT EXISTS idx_timestamp ON cache(timestamp);
    )";
    char* errMsg = nullptr;
    rc = sqlite3_exec(db_, createSql, nullptr, nullptr, &errMsg);
    if (rc != SQLITE_OK) {
        std::cerr << "[Northbound] 建表失败: " << errMsg << std::endl;
        sqlite3_free(errMsg);
        return false;
    }

    std::cout << "[Northbound] 数据库初始化成功 (maxCache=" << maxCacheRows_ << ")" << std::endl;
    return true;
}

// ========== 缓存数据（先入内存队列，由落库线程批量写入） ==========
// 优化说明：原实现每条帧同步执行 SQLite INSERT（autocommit = 每次磁盘 fsync），
// 高负载下成为吞吐瓶颈。改为入队立即返回，由 flushLoop 批量事务落库，
// 一条事务一次 fsync，把 N 条帧的磁盘开销降为 1 次。
void NorthboundManager::cacheData(const std::vector<uint8_t>& data) {
    {
        std::lock_guard<std::mutex> lock(sendMutex_);
        sendQueue_.push(data);
    }
}

// ========== 落库刷盘线程 ==========
void NorthboundManager::flushLoop() {
    while (running_.load()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        flushQueueToDb();
    }
}

// ========== 批量写入 SQLite（单事务） ==========
void NorthboundManager::flushQueueToDb() {
    std::vector<std::vector<uint8_t>> batch;
    {
        std::lock_guard<std::mutex> lock(sendMutex_);
        if (sendQueue_.empty()) return;
        batch.reserve(sendQueue_.size());
        while (!sendQueue_.empty()) {
            batch.push_back(std::move(sendQueue_.front()));
            sendQueue_.pop();
        }
    }
    if (batch.empty()) return;

    std::lock_guard<std::mutex> lock(dbMutex_);
    if (!db_) return;

    const char* insertSql = "INSERT INTO cache (timestamp, data) VALUES (strftime('%s','now'), ?);";
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, insertSql, -1, &stmt, nullptr) != SQLITE_OK) {
        std::cerr << "[Northbound] 准备插入失败: " << sqlite3_errmsg(db_) << std::endl;
        return;
    }

    char* errMsg = nullptr;
    sqlite3_exec(db_, "BEGIN;", nullptr, nullptr, &errMsg);   // 一个事务批量插入
    for (auto& d : batch) {
        sqlite3_reset(stmt);
        sqlite3_clear_bindings(stmt);
        sqlite3_bind_blob(stmt, 1, d.data(), d.size(), SQLITE_STATIC);
        if (sqlite3_step(stmt) != SQLITE_DONE) {
            std::cerr << "[Northbound] 插入数据失败: " << sqlite3_errmsg(db_) << std::endl;
        }
    }
    sqlite3_finalize(stmt);
    int rc = sqlite3_exec(db_, "COMMIT;", nullptr, nullptr, &errMsg);
    if (rc != SQLITE_OK) {
        std::cerr << "[Northbound] 提交失败: " << (errMsg ? errMsg : "") << std::endl;
        if (errMsg) sqlite3_free(errMsg);
    }

    // 检查记录数，超限则删除最旧（批量写入后才做，避免每条帧一次 COUNT 查询）
    int count = getCacheCount();
    if (count > maxCacheRows_) {
        int toDelete = count - maxCacheRows_;
        std::string deleteSql = "DELETE FROM cache WHERE id IN (SELECT id FROM cache ORDER BY id LIMIT " + std::to_string(toDelete) + ");";
        errMsg = nullptr;
        rc = sqlite3_exec(db_, deleteSql.c_str(), nullptr, nullptr, &errMsg);
        if (rc != SQLITE_OK) {
            std::cerr << "[Northbound] 删除旧记录失败: " << (errMsg ? errMsg : "") << std::endl;
            if (errMsg) sqlite3_free(errMsg);
        } else if (getenv("MULTILINK_QUIET") == nullptr) {
            std::cout << "[Northbound] 环形缓存: 删除了 " << toDelete << " 条旧记录" << std::endl;
        }
    }
}

// ========== 获取缓存记录数 ==========
int NorthboundManager::getCacheCount() {
    sqlite3_stmt* stmt = nullptr;
    const char* sql = "SELECT COUNT(*) FROM cache;";
    int rc = sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr);
    if (rc != SQLITE_OK) return 0;
    rc = sqlite3_step(stmt);
    int count = (rc == SQLITE_ROW) ? sqlite3_column_int(stmt, 0) : 0;
    sqlite3_finalize(stmt);
    return count;
}

// ========== 补发缓存数据 ==========
void NorthboundManager::fetchAndSendCachedData() {
    std::lock_guard<std::mutex> lock(dbMutex_);
    if (!db_ || socketFd_ == -1) {
        std::cout << "[Northbound] fetchAndSendCachedData: db或socket无效" << std::endl;
        return;
    }

    int count = getCacheCount();
    std::cout << "[Northbound] fetchAndSendCachedData: 缓存数=" << count << std::endl;
    if (count == 0) {
        std::cout << "[Northbound] 缓存为空，无需补发" << std::endl;
        return;
    }

    const int BATCH_SIZE = 100;
    sqlite3_stmt* stmt = nullptr;
    const char* sql = "SELECT id, data FROM cache ORDER BY id LIMIT ?;";
    int rc = sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr);
    if (rc != SQLITE_OK) {
        std::cerr << "[Northbound] 准备查询失败" << std::endl;
        return;
    }
    sqlite3_bind_int(stmt, 1, BATCH_SIZE);

    while ((rc = sqlite3_step(stmt)) == SQLITE_ROW) {
        int64_t id = sqlite3_column_int64(stmt, 0);
        const void* blob = sqlite3_column_blob(stmt, 1);
        int blobSize = sqlite3_column_bytes(stmt, 1);

        std::vector<uint8_t> data((uint8_t*)blob, (uint8_t*)blob + blobSize);

        // 发送数据（sendDataToServer 是 void，如果发送失败会调用 disconnect）
        sendDataToServer(data);

        // 如果发送失败，disconnect 会将 socketFd_ 置为 -1，此时停止补发
        if (socketFd_ == -1) {
            std::cerr << "[Northbound] 补发失败，断开连接，停止补发" << std::endl;
            sqlite3_finalize(stmt);
            return;
        }

        // 发送成功，删除该记录
        deleteSentData(id);
        std::cout << "[Northbound] 补发成功，id=" << id << std::endl;

        // 限速：每发送一条休眠 1ms，控制在 1000 帧/秒
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    sqlite3_finalize(stmt);
    std::cout << "[Northbound] 补发完成" << std::endl;
}

void NorthboundManager::deleteSentData(int64_t id) {
    sqlite3_stmt* stmt = nullptr;
    const char* sql = "DELETE FROM cache WHERE id = ?;";
    int rc = sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr);
    if (rc != SQLITE_OK) return;
    sqlite3_bind_int64(stmt, 1, id);
    sqlite3_step(stmt);
    sqlite3_finalize(stmt);
}

// ========== TCP 发送 ==========
bool NorthboundManager::sendDataToServer(const std::vector<uint8_t>& data) {
    if (socketFd_ == -1) {
        std::cout << "[Northbound] socketFd_ == -1，发送失败" << std::endl;
        return false;
    }

    ssize_t sent = send(socketFd_, data.data(), data.size(), MSG_NOSIGNAL);
    if (sent < 0) {
        if (errno != EAGAIN && errno != EWOULDBLOCK) {
            std::cerr << "[Northbound] 发送失败: " << strerror(errno) << std::endl;
            disconnect();
        }
        return false;
    }
    if (sent != (ssize_t)data.size()) {
        std::cerr << "[Northbound] 发送不完整，断开连接" << std::endl;
        disconnect();
        return false;
    }
    return true;
}
// ========== 业务接口：上报数据 ==========
void NorthboundManager::reportData(const std::vector<uint8_t>& data) {
    if (!running_.load()) return;

    if (socketFd_ == -1) {
        cacheData(data);
        return;
    }

    // 已连接，尝试发送
    sendDataToServer(data);
    // 如果发送后 socketFd_ 变为 -1（断连），说明发送失败，需要缓存
    if (socketFd_ == -1) {
        cacheData(data);
    }
}

// ========== 连接管理 ==========
bool NorthboundManager::connectToServer() {
    if (socketFd_ != -1) close(socketFd_);

    socketFd_ = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK, 0);
    if (socketFd_ < 0) return false;

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(serverPort_);
    if (inet_pton(AF_INET, serverIp_.c_str(), &addr.sin_addr) <= 0) {
        close(socketFd_);
        socketFd_ = -1;
        return false;
    }

    int ret = connect(socketFd_, (struct sockaddr*)&addr, sizeof(addr));
    if (ret < 0 && errno != EINPROGRESS) {
        close(socketFd_);
        socketFd_ = -1;
        return false;
    }

    fd_set write_fds;
    FD_ZERO(&write_fds);
    FD_SET(socketFd_, &write_fds);
    struct timeval tv = {1, 0};
    ret = select(socketFd_ + 1, nullptr, &write_fds, nullptr, &tv);
    if (ret <= 0) {
        close(socketFd_);
        socketFd_ = -1;
        return false;
    }

    int error = 0;
    socklen_t len = sizeof(error);
    if (getsockopt(socketFd_, SOL_SOCKET, SO_ERROR, &error, &len) < 0 || error != 0) {
        close(socketFd_);
        socketFd_ = -1;
        return false;
    }

    return true;
}

void NorthboundManager::disconnect() {
    if (socketFd_ != -1) {
        close(socketFd_);
        socketFd_ = -1;
    }
    backoff_.reset();  // 重置退避
}

bool NorthboundManager::isConnected() const {
    return socketFd_ != -1;
}

// ========== 工作线程主循环 ==========
void NorthboundManager::workerLoop() {
    while (running_.load()) {
        if (socketFd_ == -1) {
            int interval = backoff_.getNextInterval();
            std::cout << "[Northbound] 尝试连接 " << serverIp_ << ":" << serverPort_
                      << "，等待 " << interval << " 秒..." << std::endl;
            std::this_thread::sleep_for(std::chrono::seconds(interval));

            if (connectToServer()) {
                std::cout << "[Northbound] 连接成功！fd=" << socketFd_ << std::endl;
                backoff_.reset();

                // 连接成功后，尝试补发缓存数据
                fetchAndSendCachedData();
            }
            continue;
        }

        // 已连接，短暂休眠
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
}