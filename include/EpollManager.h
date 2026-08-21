#ifndef EPOLLMANAGER_H                 // 防止头文件重复包含
#define EPOLLMANAGER_H

#include <vector>                       // 存储事件结果
#include <functional>                   // 回调函数
#include <sys/epoll.h>                  // epoll 系统调用

// 事件类型枚举：区分是什么事件发生了
enum class EventType {
    READ_EVENT,      // 可读事件（串口有数据）
    ERROR_EVENT      // 错误事件（串口出问题了）
};

// 事件信息结构体：epoll 返回时携带的信息
struct EventInfo {
    int fd;                              // 哪个文件描述符发生了事件
    EventType type;                      // 是什么类型的事件
};

class EpollManager {
public:
    // 构造函数：创建 epoll 实例
    EpollManager();
    
    // 析构函数：关闭 epoll 实例
    ~EpollManager();
    
    // 添加一个文件描述符到 epoll 监听列表
    // fd: 要监听的文件描述符（如串口的 fd）
    // 返回值: true=成功, false=失败
    bool addFd(int fd);
    
    // 从 epoll 监听列表中移除一个文件描述符
    // fd: 要移除的文件描述符
    // 返回值: true=成功, false=失败
    bool removeFd(int fd);
    
    // 等待事件发生（阻塞）
    // timeout_ms: 超时时间（毫秒），-1=一直等，0=立即返回
    // events: 输出参数，存储发生的事件列表
    // 返回值: 发生事件的数量，-1=出错
    int wait(int timeout_ms, std::vector<EventInfo>& events);
    
    // 获取 epoll 文件描述符（一般用不到，仅供调试）
    int getEpollFd() const { return epollFd_; }
    
private:
    int epollFd_;                        // epoll 实例的文件描述符
    static const int MAX_EVENTS = 10;    // 一次最多处理10个事件
};

#endif  // EPOLLMANAGER_H