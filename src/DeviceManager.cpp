#include "DeviceManager.h"
#include <iostream>
#include <sstream>
#include <iomanip>
#include <ctime>

// ==================== 构造函数 ====================
DeviceManager::DeviceManager() {
    std::cout << "[DeviceManager] 已启动" << std::endl;
}

// ==================== 析构函数 ====================
DeviceManager::~DeviceManager() {
    std::cout << "[DeviceManager] 已停止" << std::endl;
}

// ==================== 添加设备 ====================
// 目的：注册一个新设备到管理器中
// 参数：deviceId 设备ID（1~15）
// 返回值：true=成功，false=设备已存在
bool DeviceManager::addDeviceInternal(int deviceId){

    // 检查设备是否已存在
    if (devices_.find(deviceId) != devices_.end()) {
        std::cerr << "[DeviceManager] 设备 " << deviceId << " 已存在" << std::endl;
        return false;
    }
    
    // 创建设备信息
    DeviceInfo info;
    info.deviceId = deviceId;
    info.state = DeviceState::OFFLINE;      // 初始状态：离线
    info.lastActivity = getCurrentTime();
    info.dataCount = 0;
    info.alarmCount = 0;
    
    devices_[deviceId] = info;
    lastActivity_[deviceId] = getCurrentTimestamp();
    
    std::cout << "[DeviceManager] 添加设备 " << deviceId << "，状态=离线" << std::endl;
    return true;
}



bool DeviceManager::addDevice(int deviceId){
    std::lock_guard<std::mutex> lock(mutex_);
    return addDeviceInternal(deviceId);
}

// ==================== 移除设备 ====================
bool DeviceManager::removeDevice(int deviceId) {
    std::lock_guard<std::mutex> lock(mutex_);
    
    auto it = devices_.find(deviceId);
    if (it == devices_.end()) {
        std::cerr << "[DeviceManager] 设备 " << deviceId << " 不存在" << std::endl;
        return false;
    }
    
    devices_.erase(it);
    lastActivity_.erase(deviceId);
    
    std::cout << "[DeviceManager] 移除设备 " << deviceId << std::endl;
    return true;
}

// ==================== 更新设备活动 ====================
// 目的：收到设备数据时调用，更新活动时间和状态
// 参数：deviceId 设备ID
// 返回值：当前状态



DeviceState DeviceManager::updateActivity(int deviceId) {
    std::lock_guard<std::mutex> lock(mutex_);
    
    auto it = devices_.find(deviceId);
    if (it == devices_.end()) {
        // 未知设备，自动添加
        std::cout << "[DeviceManager] 发现新设备 " << deviceId << "，自动添加" << std::endl;
        addDeviceInternal(deviceId);
        it = devices_.find(deviceId);
    }
    
    // 更新活动时间（时间字符串缓存：同一秒内复用，避免每条帧 localtime+stringstream）
    lastActivity_[deviceId] = getCurrentTimestamp();
    long long nowSec = lastActivity_[deviceId];
    if (nowSec != cachedTimeSec_) {
        cachedTimeSec_ = nowSec;
        cachedTimeStr_ = getCurrentTime();
    }
    it->second.lastActivity = cachedTimeStr_;
    it->second.dataCount++;
    
    // 根据当前状态决定新状态
    DeviceState oldState = it->second.state;
    DeviceState newState = oldState;
    
    switch (oldState) {
        case DeviceState::OFFLINE:
            newState = DeviceState::ONLINE;   // 收到数据，从离线变为在线
            break;
        case DeviceState::ONLINE:
            newState = DeviceState::WORKING;  // 持续收到数据，变为工作中
            break;
        case DeviceState::WORKING:
            newState = DeviceState::WORKING;  // 保持工作中
            break;
        case DeviceState::ALARM:
            // 告警状态下收到数据，恢复正常（变为工作中）
            newState = DeviceState::WORKING;
            std::cout << "[DeviceManager] 设备 " << deviceId << " 告警恢复" << std::endl;
            break;
    }
    
    if (oldState != newState) {
        it->second.state = newState;
        std::cout << "[DeviceManager] 设备 " << deviceId 
                  << " 状态变化: " << (int)oldState << " → " << (int)newState << std::endl;
    }
    
    return it->second.state;
}

// ==================== 设置设备状态 ====================
bool DeviceManager::setState(int deviceId, DeviceState newState) {
    std::lock_guard<std::mutex> lock(mutex_);
    
    auto it = devices_.find(deviceId);
    if (it == devices_.end()) {
        return false;
    }
    
    DeviceState oldState = it->second.state;
    it->second.state = newState;
    
    std::cout << "[DeviceManager] 设备 " << deviceId 
              << " 手动设置状态: " << (int)oldState << " → " << (int)newState << std::endl;
    return true;
}

// ==================== 获取设备状态 ====================
DeviceState DeviceManager::getState(int deviceId) const {
    std::lock_guard<std::mutex> lock(mutex_);
    
    auto it = devices_.find(deviceId);
    if (it == devices_.end()) {
        return DeviceState::OFFLINE;
    }
    
    return it->second.state;
}


uint64_t DeviceManager::getTotalDataCount() const {
    std::lock_guard<std::mutex> lock(mutex_);
    uint64_t total = 0;
    for (const auto& pair : devices_) {
        total += pair.second.dataCount;
    }
    return total;
}

// ==================== 获取设备信息 ====================
bool DeviceManager::getDeviceInfo(int deviceId, DeviceInfo& info) const {
    std::lock_guard<std::mutex> lock(mutex_);
    
    auto it = devices_.find(deviceId);
    if (it == devices_.end()) {
        return false;
    }
    
    info = it->second;
    return true;
}

// ==================== 获取所有设备ID ====================
std::vector<int> DeviceManager::getAllDeviceIds() const {
    std::lock_guard<std::mutex> lock(mutex_);
    
    std::vector<int> ids;
    for (const auto& pair : devices_) {
        ids.push_back(pair.first);
    }
    return ids;
}

// ==================== 检查心跳超时 ====================
// 目的：定时调用，检查哪些设备超时未活动
// 参数：timeoutSeconds 超时阈值（秒）
void DeviceManager::checkHeartbeat(int timeoutSeconds) {
    std::lock_guard<std::mutex> lock(mutex_);
    
    long long now = getCurrentTimestamp();
    
    for (auto& pair : devices_) {
        int deviceId = pair.first;
        DeviceInfo& info = pair.second;
        
        auto it = lastActivity_.find(deviceId);
        if (it == lastActivity_.end()) continue;
        
        long long lastTime = it->second;
        long long elapsed = now - lastTime;
        
        // 超时检查
        if (elapsed > timeoutSeconds) {
            if (info.state != DeviceState::OFFLINE && info.state != DeviceState::ALARM) {
                std::cout << "[DeviceManager] 设备 " << deviceId 
                          << " 心跳超时 (" << elapsed << "秒)，状态→离线" << std::endl;
                info.state = DeviceState::OFFLINE;
            }
        }
    }
}

// ==================== 记录告警 ====================
void DeviceManager::recordAlarm(int deviceId, const std::string& reason) {
    std::lock_guard<std::mutex> lock(mutex_);
    
    auto it = devices_.find(deviceId);
    if (it == devices_.end()) {
        // 未知设备，先添加再记录告警。
        // 注意：这里必须调用"不加锁"的 addDeviceInternal，而不是 addDevice——
        // 因为 recordAlarm 已经持有了 mutex_，std::mutex 是非递归锁，再调 addDevice
        // 会再次 lock 同一把锁，导致死锁（这是用 gdb 定位后修复的真实 bug）。
        addDeviceInternal(deviceId);
        it = devices_.find(deviceId);
    }
    
    it->second.alarmCount++;
    
    // 如果当前不是告警状态，则设为告警
    if (it->second.state != DeviceState::ALARM) {
        DeviceState oldState = it->second.state;
        it->second.state = DeviceState::ALARM;
        std::cout << "[DeviceManager] 设备 " << deviceId 
                  << " 状态变化: " << (int)oldState << " → ALARM" << std::endl;
    }
    
    std::cout << "[DeviceManager] 设备 " << deviceId << " 告警: " << reason << std::endl;
}

// ==================== 打印统计信息 ====================
void DeviceManager::printStats() const {
    std::lock_guard<std::mutex> lock(mutex_);
    
    std::cout << "\n========== 设备统计 ==========" << std::endl;
    for (const auto& pair : devices_) {
        const DeviceInfo& info = pair.second;
        
        std::string stateStr;
        switch (info.state) {
            case DeviceState::OFFLINE: stateStr = "离线"; break;
            case DeviceState::ONLINE:  stateStr = "在线"; break;
            case DeviceState::WORKING: stateStr = "工作中"; break;
            case DeviceState::ALARM:   stateStr = "告警"; break;
        }
        
        std::cout << "设备" << (int)info.deviceId 
                  << " | 状态:" << stateStr
                  << " | 收包:" << info.dataCount
                  << " | 告警:" << info.alarmCount
                  << " | 最后活动:" << info.lastActivity
                  << std::endl;
    }
    std::cout << "==============================" << std::endl;
}

// ==================== 私有辅助函数 ====================

// 获取当前时间字符串
std::string DeviceManager::getCurrentTime() const {
    auto now = std::chrono::system_clock::now();
    auto time_t = std::chrono::system_clock::to_time_t(now);
    
    std::stringstream ss;
    ss << std::put_time(std::localtime(&time_t), "%H:%M:%S");
    return ss.str();
}

// 获取当前时间戳（秒）
long long DeviceManager::getCurrentTimestamp() const {
    auto now = std::chrono::system_clock::now();
    return std::chrono::duration_cast<std::chrono::seconds>(now.time_since_epoch()).count();
}