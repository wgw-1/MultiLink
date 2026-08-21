#include "TcpServer.h"
#include <unistd.h>
#include <fcntl.h>
#include <cstring>
#include <iostream>
#include <ctime>
#include <sys/epoll.h>
#include <errno.h>
#include <algorithm>
#include <cstdlib>   // getenv

// 接收缓冲区大小
static constexpr size_t RECV_BUFFER_SIZE = 4096;

TcpServer::TcpServer()
    : listenFd_(-1)
    , port_(0)
    , maxConnections_(-1)
    , running_(false) {
}

TcpServer::~TcpServer() {
    stop();
}

bool TcpServer::start(int port, int maxConnections) {
    if (running_.load()) {
        std::cerr << "[TcpServer] 服务器已在运行" << std::endl;
        return false;
    }
    
    port_ = port;
    maxConnections_ = maxConnections;
    
    // 创建 socket
    listenFd_ = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK, 0);
    if (listenFd_ < 0) {
        std::cerr << "[TcpServer] 创建socket失败: " << strerror(errno) << std::endl;
        return false;
    }
    
    // 设置 SO_REUSEADDR，允许端口复用
    int opt = 1;
    if (setsockopt(listenFd_, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt)) < 0) {
        std::cerr << "[TcpServer] setsockopt失败: " << strerror(errno) << std::endl;
        close(listenFd_);
        return false;
    }
    
    // 绑定地址
    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = INADDR_ANY;
    addr.sin_port = htons(port);
    
    if (bind(listenFd_, (struct sockaddr*)&addr, sizeof(addr)) < 0) {
        std::cerr << "[TcpServer] 绑定端口 " << port << " 失败: " << strerror(errno) << std::endl;
        close(listenFd_);
        return false;
    }
    
    // 开始监听
    if (listen(listenFd_, SOMAXCONN) < 0) {
        std::cerr << "[TcpServer] 监听失败: " << strerror(errno) << std::endl;
        close(listenFd_);
        return false;
    }
    
    running_.store(true);
    std::cout << "[TcpServer] 已启动，监听端口 " << port << "，fd=" << listenFd_ << std::endl;
    
    return true;
}

void TcpServer::stop() {
    if (!running_.load()) {
        return;
    }
    
    running_.store(false);
    
    // 关闭所有客户端连接
    {
        std::lock_guard<std::mutex> lock(connMutex_);
        for (auto& pair : connections_) {
            close(pair.first);
        }
        connections_.clear();
    }
    
    // 关闭监听socket
    if (listenFd_ >= 0) {
        close(listenFd_);
        listenFd_ = -1;
    }
    
    std::cout << "[TcpServer] 已停止" << std::endl;
}

void TcpServer::acceptNewConnection() {
    if (!running_.load()) return;
    
    // 检查连接数限制
    {
        std::lock_guard<std::mutex> lock(connMutex_);
        if (maxConnections_ > 0 && connections_.size() >= (size_t)maxConnections_) {
            std::cerr << "[TcpServer] 达到最大连接数 " << maxConnections_ << "，拒绝新连接" << std::endl;
            return;
        }
    }
    
    struct sockaddr_in clientAddr;
    socklen_t addrLen = sizeof(clientAddr);
    
    while (true) {
        int clientFd = accept4(listenFd_, (struct sockaddr*)&clientAddr, &addrLen, SOCK_NONBLOCK);
        if (clientFd < 0) {
            if (errno != EAGAIN && errno != EWOULDBLOCK) {
                std::cerr << "[TcpServer] accept失败: " << strerror(errno) << std::endl;
            }
            break;
        }
        
        std::string clientIp = inet_ntoa(clientAddr.sin_addr);
        uint16_t clientPort = ntohs(clientAddr.sin_port);
        
        {
            std::lock_guard<std::mutex> lock(connMutex_);
            connections_[clientFd] = {clientIp, clientPort, time(nullptr)};
        }
        
        std::cout << "[TcpServer] 新连接 fd=" << clientFd 
                  << " from " << clientIp << ":" << clientPort << std::endl;
        
        if (connCallback_) {
            connCallback_(clientFd, clientIp, clientPort);
        }
    }
}

void TcpServer::handleReadable(int fd) {
    // 调试日志：每次读事件一行，高负载下刷屏拖慢吞吐，静默模式下关闭
    if (getenv("MULTILINK_QUIET") == nullptr) {
        std::cout << "[TcpServer] handleReadable called, fd=" << fd << std::endl;
    }
    uint8_t buffer[RECV_BUFFER_SIZE];
    
    while (true) {
        ssize_t n = read(fd, buffer, sizeof(buffer));
        
        if (n > 0) {
            if (dataCallback_) {
                std::vector<uint8_t> data(buffer, buffer + n);
                dataCallback_(fd, data);
            }
        } else if (n == 0) {
            std::cout << "[TcpServer] 连接关闭 fd=" << fd << std::endl;
            closeConnection(fd);
            if (disconnectCallback_) {
                disconnectCallback_(fd);
            }
            break;
        } else {
            if (errno == EAGAIN || errno == EWOULDBLOCK) {
                break;
            } else {
                std::cerr << "[TcpServer] read错误 fd=" << fd << ": " << strerror(errno) << std::endl;
                closeConnection(fd);
                if (disconnectCallback_) {
                    disconnectCallback_(fd);
                }
                break;
            }
        }
    }
}

std::vector<int> TcpServer::getActiveConnections() const {
    std::lock_guard<std::mutex> lock(connMutex_);
    std::vector<int> fds;
    for (const auto& pair : connections_) {
        fds.push_back(pair.first);
    }
    return fds;
}

bool TcpServer::isActiveConnection(int fd) const {
    std::lock_guard<std::mutex> lock(connMutex_);
    return connections_.find(fd) != connections_.end();
}

void TcpServer::closeConnection(int fd) {
    {
        std::lock_guard<std::mutex> lock(connMutex_);
        auto it = connections_.find(fd);
        if (it == connections_.end()) {
            return;
        }
        connections_.erase(it);
    }
    
    close(fd);
    std::cout << "[TcpServer] 已关闭连接 fd=" << fd << std::endl;
}

bool TcpServer::sendData(int fd, const uint8_t* data, size_t len) {
    if (!running_.load()) return false;
    
    {
        std::lock_guard<std::mutex> lock(connMutex_);
        if (connections_.find(fd) == connections_.end()) {
            return false;
        }
    }
    
    ssize_t sent = write(fd, data, len);
    if (sent < 0) {
        if (errno != EAGAIN && errno != EWOULDBLOCK) {
            std::cerr << "[TcpServer] 发送数据失败 fd=" << fd << ": " << strerror(errno) << std::endl;
            return false;
        }
        return sent == (ssize_t)len;
    }
    
    return sent == (ssize_t)len;
}

bool TcpServer::sendData(int fd, const std::vector<uint8_t>& data) {
    return sendData(fd, data.data(), data.size());
}