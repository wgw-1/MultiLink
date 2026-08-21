#include "EpollManager.h"
#include <unistd.h>
#include <cstring>
#include <iostream>

// ==================== 构造函数 ====================
EpollManager::EpollManager() {
    epollFd_ = epoll_create1(0);
    if (epollFd_ == -1) {
        std::cerr << "EpollManager: epoll_create1 failed" << std::endl;
    }
}

// ==================== 析构函数 ====================
EpollManager::~EpollManager() {
    if (epollFd_ != -1) {
        close(epollFd_);
        epollFd_ = -1;
    }
}

// ==================== 添加文件描述符 ====================
bool EpollManager::addFd(int fd) {
    if (epollFd_ == -1) {
        std::cerr << "EpollManager: epoll not initialized" << std::endl;
        return false;
    }
    
    struct epoll_event event;
    memset(&event, 0, sizeof(event));
    event.events = EPOLLIN | EPOLLET;
    event.data.fd = fd;
    
    int result = epoll_ctl(epollFd_, EPOLL_CTL_ADD, fd, &event);
    if (result == -1) {
        std::cerr << "EpollManager: addFd failed for fd=" << fd << std::endl;
        return false;
    }
    return true;
}

// ==================== 移除文件描述符 ====================
bool EpollManager::removeFd(int fd) {
    if (epollFd_ == -1) {
        std::cerr << "EpollManager: epoll not initialized" << std::endl;
        return false;
    }
    
    int result = epoll_ctl(epollFd_, EPOLL_CTL_DEL, fd, nullptr);
    if (result == -1) {
        std::cerr << "EpollManager: removeFd failed for fd=" << fd << std::endl;
        return false;
    }
    return true;
}

// ==================== 等待事件 ====================
int EpollManager::wait(int timeout_ms, std::vector<EventInfo>& events) {
    if (epollFd_ == -1) {
        std::cerr << "EpollManager: epoll not initialized" << std::endl;
        return -1;
    }
    
    struct epoll_event epollEvents[MAX_EVENTS];
    int nfds = epoll_wait(epollFd_, epollEvents, MAX_EVENTS, timeout_ms);
    
    if (nfds == -1) {
        std::cerr << "EpollManager: epoll_wait failed" << std::endl;
        return -1;
    }
    
    events.clear();
    for (int i = 0; i < nfds; i++) {
        EventInfo info;
        info.fd = epollEvents[i].data.fd;
        if (epollEvents[i].events & EPOLLIN) {
            info.type = EventType::READ_EVENT;
        } else if (epollEvents[i].events & EPOLLERR) {
            info.type = EventType::ERROR_EVENT;
        } else {
            continue;
        }
        events.push_back(info);
    }
    return events.size();
}