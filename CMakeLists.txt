cmake_minimum_required(VERSION 3.10)
project(MultiLink)
set(CMAKE_CXX_STANDARD 14)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# 添加编译选项（忽略警告，只显示错误）
set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -Wall -pthread -g")

find_package(Threads REQUIRED)
find_package(SQLite3 REQUIRED)
# ==================== 主程序 ====================
add_executable(multilink
    src/main.cpp
    src/SerialPort.cpp
    src/ProtocolParse.cpp
    src/EpollManager.cpp      # ← 确保这行存在！
    src/RingBuffer.cpp
    src/ThreadPool.cpp
    src/DeviceManager.cpp
    src/CanBridge.cpp
    src/TcpServer.cpp
    src/NorthboundManager.cpp
    src/SomeIp.cpp           # 新增：极简 SOME/IP 发布订阅（智驾车载通信）
    src/can_utils.cpp        # 新增：位提取算法（Intel/Motorola）
    src/DbcParser.cpp        # 新增：DBC 文件正则解析
)

target_include_directories(multilink PRIVATE include ${SQLITE3_INCLUDE_DIRS})
target_link_libraries(multilink 
    ${CMAKE_THREAD_LIBS_INIT}
    rt
    sqlite3
)

# ==================== 压力测试 ====================
add_executable(stress_test
    src/stress_test.cpp
    src/ProtocolParse.cpp
    src/CanBridge.cpp
    src/DbcParser.cpp        # CanBridge 依赖 DBC 解析
    src/can_utils.cpp        # CanBridge 依赖位提取算法
)

target_include_directories(stress_test PRIVATE include)
target_link_libraries(stress_test 
    ${CMAKE_THREAD_LIBS_INIT}
    rt
)

# ==================== TCP 客户端测试 ====================
add_executable(tcp_client_test
    src/tcp_client_test.cpp
)

target_link_libraries(tcp_client_test 
    ${CMAKE_THREAD_LIBS_INIT}
)
