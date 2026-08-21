#ifndef TCP_SERVER_H
#define TCP_SERVER_H

#include <string>
#include <vector>
#include <functional>
#include <atomic>
#include <memory>
#include <mutex>
#include <unordered_map>  // 添加这个头文件！
#include <netinet/in.h>
#include <sys/socket.h>
#include <arpa/inet.h>

// TCP 连接信息
struct TcpConnection {
    int fd;
    std::string clientIp;
    uint16_t clientPort;
    time_t connectTime;
};

// TCP 服务器类 - 与 EpollManager 配合使用
class TcpServer {
public:
    // 数据回调：收到完整数据时调用
    using DataCallback = std::function<void(int fd, const std::vector<uint8_t>& data)>;
    // 连接回调：新连接建立时调用
    using ConnectionCallback = std::function<void(int fd, const std::string& ip, uint16_t port)>;
    // 断开回调：连接断开时调用
    using DisconnectCallback = std::function<void(int fd)>;

    TcpServer();
    ~TcpServer();

    bool start(int port, int maxConnections = -1);
    void stop();
    int getListenFd() const { return listenFd_; }
    std::vector<int> getActiveConnections() const;
    bool isActiveConnection(int fd) const;   // O(1) 查询（主循环逐事件调用，避免每次重建列表）
    void closeConnection(int fd);
    bool sendData(int fd, const uint8_t* data, size_t len);
    bool sendData(int fd, const std::vector<uint8_t>& data);
    
    void setDataCallback(DataCallback cb) { dataCallback_ = cb; }
    void setConnectionCallback(ConnectionCallback cb) { connCallback_ = cb; }
    void setDisconnectCallback(DisconnectCallback cb) { disconnectCallback_ = cb; }
    
    void acceptNewConnection();
    void handleReadable(int fd);
    bool isRunning() const { return running_.load(); }

private:
    struct ConnectionInfo {
        std::string ip;
        uint16_t port;
        time_t connectTime;
    };
    
    int listenFd_;
    int port_;
    int maxConnections_;
    std::atomic<bool> running_;
    mutable std::mutex connMutex_;
    std::unordered_map<int, ConnectionInfo> connections_;  // 现在可以正确编译了
    DataCallback dataCallback_;
    ConnectionCallback connCallback_;
    DisconnectCallback disconnectCallback_;
};

#endif // TCP_SERVER_H