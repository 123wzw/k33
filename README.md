# 无人机视频流与控制系统

一个完整的无人机视频流传输与控制系统，包含三个主要组件：

- **信令服务器** (Go): 处理 WebRTC 信令交换和 MAVLink 命令转发
- **无人机端** (C++ + GStreamer): 采集摄像头画面并通过 WebRTC 推流
- **地面站** (Electron + Vue): 接收视频流并发送 MAVLink 飞控指令

## 系统架构

```
┌─────────────┐        ┌──────────────┐        ┌──────────────┐
│  无人机端   │        │  信令服务器   │        │   地面站     │
│  (C++)      │◄──────►│    (Go)      │◄──────►│  (Electron)  │
│  GStreamer  │  WebRTC│  WebSocket   │  WebRTC│  Vue + WebRTC│
│  摄像头采集  │  信令  │  MAVLink转发 │  视频  │  视频播放     │
└─────────────┘        └──────────────┘        └──────┬───────┘
                                                       │
                                                       ▼
                                                  MAVLink 控制
                                                  (起飞/降落/模式)
```

## 功能特性

- ✅ **低延迟视频流**: WebRTC 技术实现 < 500ms 延迟
- ✅ **H.264 编码**: 高效视频压缩
- ✅ **MAVLink 协议**: 标准无人机飞控协议
- ✅ **实时控制**: 解锁/上锁、起飞、降落、模式切换
- ✅ **延迟监控**: 实时显示视频延迟
- ✅ **系统日志**: 完整的操作日志记录

## 环境要求

### 信令服务器
- Go 1.21+

### 无人机端
- GStreamer 1.18+ (包含 webrtc, x264, rtp 插件)
- libsoup 3.0+
- json-glib 1.0+
- CMake 3.16+
- GCC/Clang (支持 C++17)

### 地面站
- Node.js 18+
- npm 或 yarn

## 快速开始

### 1. 启动信令服务器

```bash
# Windows
start_server.bat

# 或手动
cd server
go mod tidy
go run main.go
```

服务器将在 `http://localhost:8080` 启动。

### 2. 启动地面站

```bash
# Windows
start_groundstation.bat

# 或手动
cd groundstation
npm install
npm start
```

### 3. 编译并启动无人机端

#### Linux 环境:

```bash
cd drone
mkdir build && cd build
cmake ..
make
./drone_streamer ws://localhost:8080
```

## API 端点

| 端点 | 协议 | 说明 |
|------|------|------|
| `/ws/drone` | WebSocket | 无人机 WebRTC 信令通道 |
| `/ws/ground` | WebSocket | 地面站 WebRTC 信令通道 |
| `/ws/mavlink` | WebSocket | MAVLink 命令转发通道 |
| `/health` | HTTP | 健康检查 |

## MAVLink 命令支持

| 命令 | MAVLink ID | 说明 |
|------|-----------|------|
| 解锁/上锁 | 400 (MAV_CMD_COMPONENT_ARM_DISARM) | 无人机解锁或上锁 |
| 起飞 | 22 (MAV_CMD_NAV_TAKEOFF) | 起飞到指定高度 |
| 降落 | 21 (MAV_CMD_NAV_LAND) | 自动降落 |
| 模式切换 | 11 (SET_MODE) | 切换飞行模式 (GUIDED/LOITER/RTL/LAND) |

## 视频管道配置

无人机端使用的 GStreamer 管道:

```
v4l2src ! videoconvert ! x264enc tune=zerolatency speed-preset=ultrafast ! rtph264pay ! webrtcbin
```

优化参数:
- **tune=zerolatency**: 零延迟编码模式
- **speed-preset=ultrafast**: 最快编码速度
- **config-interval=-1**: 禁用 SPS/PPS 间隔发送

## 延迟优化

系统已进行以下优化以确保 < 500ms 延迟:

1. **编码优化**: x264 zerolatency 模式
2. **网络优化**: WebRTC UDP 传输 + NACK
3. **Jitter Buffer**: 动态调整缓冲大小
4. **码率控制**: 2Mbps 恒定码率

## 项目结构

```
.
├── server/                 # 信令服务器 (Go)
│   ├── main.go
│   └── go.mod
├── drone/                  # 无人机端 (C++)
│   ├── main.cpp
│   ├── websocket_client.h/cpp
│   ├── webrtc_manager.h/cpp
│   ├── mavlink_handler.h/cpp
│   └── CMakeLists.txt
├── groundstation/          # 地面站 (Electron + Vue)
│   ├── main.js
│   ├── index.html
│   ├── app.js
│   └── package.json
├── config/                 # 配置文件
│   └── config.json
├── start_server.bat        # Windows 启动脚本
└── start_groundstation.bat
```

## 故障排除

### 视频无画面
1. 检查无人机摄像头是否正常工作
2. 确认信令服务器已启动
3. 查看无人机端日志确认 WebRTC 连接状态

### MAVLink 命令无响应
1. 确认无人机端已连接飞控
2. 检查 MAVLink 串口配置
3. 查看系统日志确认命令已发送

### 高延迟 (>500ms)
1. 检查网络带宽
2. 降低视频分辨率或码率
3. 确认使用有线或 5GHz WiFi 连接

## 许可证

MIT License
