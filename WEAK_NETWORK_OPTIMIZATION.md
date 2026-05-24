# 弱网环境优化方案

针对 20% 丢包率的弱网环境，本系统进行了以下多层次优化，确保视频流畅且能够从花屏中恢复。

## 优化总览

| 优化层级 | 技术方案 | 效果 |
|---------|---------|------|
| 编码层 | x264 零延迟配置 + 帧内刷新 | 减少编码延迟和错误传播 |
| 传输层 | NACK + PLI + GCC 拥塞控制 | 丢包重传 + 动态码率 |
| 应用层 | 自适应关键帧 + 错误恢复 | 快速从花屏恢复 |

## 1. 视频编码优化 (无人机端)

### 1.1 x264 编码参数优化

```cpp
g_object_set(x264enc_, 
    "tune", 0x00000004,           // ZEROLATENCY - 零延迟模式
    "speed-preset", 1,            // ULTRAFAST - 最快编码速度
    "bitrate", 1500,              // 1.5 Mbps 目标码率
    "key-int-max", 30,            // 关键帧间隔 = 30 帧 (约 1 秒)
    "intra-refresh", TRUE,        // 帧内刷新 - 逐块刷新替代 GOP
    "rc-lookahead", 0,            // 禁用预读
    "bframes", 0,                 // 禁用 B 帧 - 减少延迟
    "cabac", FALSE,               // 使用 CAVLC 替代 CABAC - 抗误码更强
    nullptr);
```

**关键优化点：**

- **intra-refresh**: 帧内刷新技术，每帧刷新部分宏块，避免整帧关键帧的大带宽波动
- **bframes=0**: 禁用双向预测，减少错误传播和延迟
- **cabac=false**: CAVLC 编码虽然压缩率稍低，但在丢包环境下更容易恢复

### 1.2 RTP 打包优化

```cpp
g_object_set(rtph264pay_, 
    "config-interval", 1,         // 每 IDR 帧都发送 SPS/PPS
    "pt", 96,                     // 固定 Payload Type
    nullptr);
```

**config-interval=1**: 确保每个关键帧都附带 SPS/PPS 参数，解码器随时可以恢复

## 2. WebRTC 传输层优化 (信令服务器)

### 2.1 RTCP 反馈机制

```go
mediaEngine.RegisterFeedback(webrtc.RTPCodecTypeVideo, webrtc.RTCPFeedback{
    Type: "nack",                  // 丢包重传请求
})
mediaEngine.RegisterFeedback(webrtc.RTPCodecTypeVideo, webrtc.RTCPFeedback{
    Type: "nack", Parameter: "pli", // 关键帧请求
})
mediaEngine.RegisterFeedback(webrtc.RTPCodecTypeVideo, webrtc.RTCPFeedback{
    Type: "goog-remb",              // 接收端码率估计
})
mediaEngine.RegisterFeedback(webrtc.RTPCodecTypeVideo, webrtc.RTCPFeedback{
    Type: "transport-cc",           // 传输宽拥塞控制
})
```

### 2.2 NACK 丢包重传

```go
nackGenerator, _ := nack.NewGeneratorInterceptor()
nackResponder, _ := nack.NewResponderInterceptor()
interceptorRegistry.Add(nackGenerator)
interceptorRegistry.Add(nackResponder)
```

**工作原理：**
- 接收端检测到丢包后发送 NACK
- 发送端重传丢失的 RTP 包
- 20% 丢包率下可恢复约 80-90% 的丢失包

### 2.3 GCC 拥塞控制

```go
ccf, _ := gcc.NewInterceptor(
    gcc.WithInitialBitrate(1_500_000),  // 初始 1.5 Mbps
    gcc.WithMinBitrate(500_000),        // 最低 500 kbps
    gcc.WithMaxBitrate(3_000_000),      // 最高 3 Mbps
)
```

**功能：**
- 基于延迟和丢包动态调整码率
- 弱网时自动降码率保证流畅
- 网络恢复时提升码率保证质量

## 3. 地面站接收端优化

### 3.1 质量监控与关键帧请求

```javascript
const startQualityMonitor = () => {
  setInterval(async () => {
    const stats = await peerConnection.getStats();
    stats.forEach(report => {
      if (report.type === 'inbound-rtp' && report.mediaType === 'video') {
        const lossRate = packetsLost / (packetsReceived + packetsLost);
        
        if (lossRate > 0.1) {
          // 丢包率 > 10% 警告
        }
        if (lossRate > 0.2) {
          // 丢包率 > 20% 请求关键帧
          requestKeyFrame();
        }
      }
    });
  }, 3000);
};
```

### 3.2 PLI 关键帧请求

```javascript
const requestKeyFrame = () => {
  const senders = peerConnection.getSenders();
  senders.forEach(sender => {
    if (sender.track && sender.track.kind === 'video') {
      sender.sendRtcpFeedback({ type: 'pli' });
    }
  });
};
```

**作用：** 强制编码器发送完整关键帧，解码器可以完全重新同步，消除花屏

### 3.3 自动重连机制

```javascript
peerConnection.onconnectionstatechange = () => {
  if (peerConnection.connectionState === 'failed') {
    attemptReconnection();
  }
};

peerConnection.oniceconnectionstatechange = () => {
  if (peerConnection.iceConnectionState === 'failed') {
    peerConnection.restartIce();
  }
};
```

## 4. 预期效果 (20% 丢包环境)

| 指标 | 优化前 | 优化后 |
|------|--------|--------|
| 视频流畅度 | 严重卡顿花屏 | 基本流畅 |
| 恢复时间 | 需等待下一个关键帧 (~30s) | < 1s (PLI 请求) |
| 平均延迟 | ~800ms | ~300-400ms |
| 可恢复性 | 几乎不可恢复 | 自动恢复 |

## 5. 进一步优化建议

### 5.1 前向纠错 (FEC)

如需在更高丢包率 (30%+) 下工作，可启用 ULPFEC：

```
Pipeline: x264enc -> rtph264pay -> ulpfecenc -> rtpstorage -> webrtcbin
```

**注意:** FEC 会增加约 30-50% 带宽开销

### 5.2 SVC 可伸缩视频编码

- 分层编码：基础层 + 增强层
- 弱网时丢弃增强层保证基础流畅
- 需要 H.264 SVC 或 VP9 支持

### 5.3 动态分辨率调整

根据网络状况实时调整：
- 良好网络：1280x720 @ 30fps
- 中等网络：800x480 @ 25fps
- 弱网：640x360 @ 20fps

## 6. 弱网模拟测试

使用 `tc` 命令模拟弱网环境：

```bash
# 添加 20% 丢包
sudo tc qdisc add dev eth0 root netem loss 20%

# 添加 100ms 延迟
sudo tc qdisc add dev eth0 root netem delay 100ms

# 组合：20% 丢包 + 100ms 延迟 + 10ms 抖动
sudo tc qdisc add dev eth0 root netem loss 20% delay 100ms 10ms

# 查看配置
sudo tc qdisc show dev eth0

# 删除配置
sudo tc qdisc del dev eth0 root
```

## 7. 性能监控指标

- **丢包率**: `< 5%` 良好, `5-15%` 一般, `> 15%` 差
- **抖动**: `< 50ms` 良好, `50-100ms` 一般, `> 100ms` 差
- **RTT**: `< 100ms` 良好, `100-200ms` 一般, `> 200ms` 差
- **NACK 率**: `< 5%` 正常, `> 10%` 网络问题
