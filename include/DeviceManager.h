#ifndef DEVICEMANAGER_H
#define DEVICEMANAGER_H

#include <string>
#include <chrono>
#include <mutex>
#include <map>
#include <vector>

// 设备状态枚举
enum class DeviceState {
    OFFLINE,    // 离线：从未收到过数据，或心跳超时
    ONLINE,     // 在线：已连接，但暂无业务数据
    WORKING,    // 工作中：正在收发数据
    ALARM       // 告警：设备异常
};

// 设备信息结构体
struct DeviceInfo {
    int deviceId;               // 设备ID（1~15）
    DeviceState state;          // 当前状态
    std::string lastActivity;   // 最后活动时间（字符串格式，便于调试）
    int dataCount;              // 收到数据包总数
    int alarmCount;             // 告警次数
};

// 设备管理器（管理多台设备的状态）
class DeviceManager {
public:
    DeviceManager();
    ~DeviceManager();
    
    // 添加设备（注册到管理器）
    // deviceId: 设备ID
    // 返回值: true=成功，false=设备已存在
    bool addDeviceInternal(int deviceId);
    bool addDevice(int deviceId);
    
    // 移除设备
    bool removeDevice(int deviceId);
    
    // 更新设备活动（收到数据时调用）
    // deviceId: 设备ID
    // 返回值: 当前状态
    DeviceState updateActivity(int deviceId);
    
    // 设置设备状态
    bool setState(int deviceId, DeviceState newState);
    
    // 获取设备状态
    DeviceState getState(int deviceId) const;
    
    // 获取设备信息
    bool getDeviceInfo(int deviceId, DeviceInfo& info) const;
    
    // 获取所有设备ID
    std::vector<int> getAllDeviceIds() const;
    
    // 检查心跳超时（需要定时调用）
    // timeoutSeconds: 超时阈值（秒），超过此时间未活动则设为离线
    void checkHeartbeat(int timeoutSeconds);
    
    // 记录告警
    void recordAlarm(int deviceId, const std::string& reason);
    
    // 打印统计数据
    void printStats() const;
    uint64_t getTotalDataCount() const;
private:
    // 获取当前时间字符串
    std::string getCurrentTime() const;
    
    // 获取当前时间戳（秒）
    long long getCurrentTimestamp() const;
    
    mutable std::mutex mutex_;              // 保护设备列表（多线程安全）
    std::map<int, DeviceInfo> devices_;     // 设备ID → 设备信息
    std::map<int, long long> lastActivity_; // 设备ID → 最后活动时间戳
    // 时间字符串缓存：每秒只格式化一次，避免每条帧都做 localtime+stringstream
    mutable std::string cachedTimeStr_;
    mutable long long cachedTimeSec_ = -1;
};

#endif