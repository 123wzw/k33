const { createApp, ref, computed, onMounted, onUnmounted, watch, nextTick } = Vue;
const { ipcRenderer } = require('electron');
const fs = require('fs');

createApp({
  setup() {
    const serverAddress = ref('ws://localhost:8080');
    const videoConnected = ref(false);
    const mavlinkConnected = ref(false);
    const connecting = ref(false);
    const takeoffAltitude = ref(10);
    const latency = ref(0);
    const videoElement = ref(null);
    const logs = ref([]);
    let logId = 0;

    let wsSignaling = null;
    let wsMAVLink = null;
    let peerConnection = null;
    let latencyInterval = null;

    const isRecording = ref(false);
    const recordingTime = ref('00:00:00');
    const recordings = ref([]);
    const showPlayer = ref(false);
    const currentRecording = ref(null);
    const playerVideo = ref(null);

    let mediaRecorder = null;
    let recordedChunks = [];
    let recordingStartTime = null;
    let recordingTimer = null;

    const latencyClass = computed(() => {
      if (latency.value < 200) return 'good';
      if (latency.value < 400) return 'warning';
      return 'bad';
    });

    const addLog = (message, type = 'info') => {
      const time = new Date().toLocaleTimeString('zh-CN', { hour12: false });
      logs.value.unshift({
        id: logId++,
        time,
        message,
        type
      });
      if (logs.value.length > 50) {
        logs.value.pop();
      }
    };

    const connect = async () => {
      if (connecting.value) return;
      connecting.value = true;

      try {
        await disconnect();
        addLog('正在连接服务器...', 'info');
        await connectSignaling();
        await connectMAVLink();
      } catch (error) {
        addLog(`连接失败: ${error.message}`, 'error');
      } finally {
        connecting.value = false;
      }
    };

    const connectSignaling = () => {
      return new Promise((resolve, reject) => {
        const wsUrl = serverAddress.value + '/ws/ground';
        wsSignaling = new WebSocket(wsUrl);

        wsSignaling.onopen = () => {
          addLog('信令服务器已连接', 'success');
          initWebRTC();
          resolve();
        };

        wsSignaling.onerror = (error) => {
          addLog('信令服务器连接错误', 'error');
          reject(new Error('Signaling connection failed'));
        };

        wsSignaling.onclose = () => {
          videoConnected.value = false;
          addLog('信令服务器已断开', 'warning');
        };

        wsSignaling.onmessage = (event) => {
          const msg = JSON.parse(event.data);
          handleSignalingMessage(msg);
        };
      });
    };

    const connectMAVLink = () => {
      return new Promise((resolve, reject) => {
        const wsUrl = serverAddress.value + '/ws/mavlink';
        wsMAVLink = new WebSocket(wsUrl);

        wsMAVLink.onopen = () => {
          mavlinkConnected.value = true;
          addLog('MAVLink 已连接', 'success');
          resolve();
        };

        wsMAVLink.onerror = (error) => {
          addLog('MAVLink 连接错误', 'error');
          reject(new Error('MAVLink connection failed'));
        };

        wsMAVLink.onclose = () => {
          mavlinkConnected.value = false;
          addLog('MAVLink 已断开', 'warning');
        };

        wsMAVLink.onmessage = (event) => {
          console.log('MAVLink message:', event.data);
        };
      });
    };

    const disconnect = async () => {
      if (latencyInterval) {
        clearInterval(latencyInterval);
        latencyInterval = null;
      }

      if (peerConnection) {
        peerConnection.close();
        peerConnection = null;
      }

      if (wsSignaling) {
        wsSignaling.close();
        wsSignaling = null;
      }

      if (wsMAVLink) {
        wsMAVLink.close();
        wsMAVLink = null;
      }

      videoConnected.value = false;
      mavlinkConnected.value = false;

      if (videoElement.value) {
        videoElement.value.srcObject = null;
      }

      addLog('已断开所有连接', 'info');
    };

    const initWebRTC = async () => {
      const config = {
        iceServers: [
          { urls: 'stun:stun.l.google.com:19302' },
          { urls: 'stun:stun1.l.google.com:19302' }
        ],
        bundlePolicy: 'max-bundle',
        rtcpMuxPolicy: 'require',
        iceCandidatePoolSize: 10
      };

      peerConnection = new RTCPeerConnection(config);

      peerConnection.ontrack = (event) => {
        addLog('接收到视频流', 'success');
        if (videoElement.value) {
          const video = videoElement.value;
          video.srcObject = event.streams[0];
          
          video.addEventListener('loadedmetadata', () => {
            addLog(`视频分辨率: ${video.videoWidth}x${video.videoHeight}`, 'info');
          });

          video.addEventListener('error', (e) => {
            addLog(`视频播放错误: ${e}`, 'error');
          });

          video.addEventListener('stalled', () => {
            addLog('视频缓冲中，请求关键帧...', 'warning');
            requestKeyFrame();
          });
        }
        videoConnected.value = true;
        startLatencyMeasurement();
        startQualityMonitor();
      };

      peerConnection.onicecandidate = (event) => {
        if (event.candidate) {
          sendSignalingMessage('candidate', {
            candidate: event.candidate.candidate,
            sdpMid: event.candidate.sdpMid,
            sdpMLineIndex: event.candidate.sdpMLineIndex
          });
        }
      };

      peerConnection.onconnectionstatechange = () => {
        addLog(`连接状态: ${peerConnection.connectionState}`, 'info');
        if (peerConnection.connectionState === 'connected') {
          addLog('WebRTC 连接成功!', 'success');
        } else if (peerConnection.connectionState === 'failed') {
          addLog('连接失败，尝试重新连接...', 'error');
          attemptReconnection();
        } else if (peerConnection.connectionState === 'disconnected') {
          addLog('连接断开，等待恢复...', 'warning');
        }
      };

      peerConnection.oniceconnectionstatechange = () => {
        console.log('ICE state:', peerConnection.iceConnectionState);
        if (peerConnection.iceConnectionState === 'disconnected') {
          addLog('ICE 连接断开，尝试恢复...', 'warning');
        } else if (peerConnection.iceConnectionState === 'failed') {
          addLog('ICE 连接失败，重启 ICE...', 'error');
          peerConnection.restartIce();
        }
      };

      peerConnection.onsignalingstatechange = () => {
        console.log('Signaling state:', peerConnection.signalingState);
      };

      addLog('WebRTC 初始化完成', 'info');
    };

    const requestKeyFrame = () => {
      if (!peerConnection) return;
      
      const senders = peerConnection.getSenders();
      senders.forEach(sender => {
        if (sender.track && sender.track.kind === 'video') {
          try {
            sender.sendRtcpFeedback({ type: 'pli' });
          } catch (e) {
            console.log('PLI feedback not supported');
          }
        }
      });
    };

    const startQualityMonitor = () => {
      setInterval(async () => {
        if (!peerConnection || peerConnection.connectionState !== 'connected') return;

        const stats = await peerConnection.getStats();
        let packetsLost = 0;
        let packetsReceived = 0;
        let jitter = 0;

        stats.forEach(report => {
          if (report.type === 'inbound-rtp' && report.mediaType === 'video') {
            packetsLost = report.packetsLost || 0;
            packetsReceived = report.packetsReceived || 0;
            jitter = report.jitter || 0;

            const lossRate = packetsReceived > 0 ? (packetsLost / (packetsReceived + packetsLost)) : 0;
            
            if (lossRate > 0.1) {
              addLog(`丢包率过高: ${(lossRate * 100).toFixed(1)}%`, 'warning');
              if (lossRate > 0.2) {
                requestKeyFrame();
              }
            }
          }
        });
      }, 3000);
    };

    const attemptReconnection = () => {
      if (!wsSignaling || wsSignaling.readyState !== WebSocket.OPEN) {
        addLog('信令连接已断开，重新连接...', 'warning');
        connect();
      } else {
        addLog('重启 ICE 连接...', 'info');
        peerConnection.restartIce();
      }
    };

    const handleSignalingMessage = async (msg) => {
      if (!peerConnection) return;

      switch (msg.type) {
        case 'offer':
          await peerConnection.setRemoteDescription(new RTCSessionDescription({
            type: 'offer',
            sdp: msg.payload.sdp
          }));
          addLog('收到 SDP Offer', 'info');

          const answer = await peerConnection.createAnswer();
          await peerConnection.setLocalDescription(answer);
          sendSignalingMessage('answer', { sdp: answer.sdp });
          addLog('发送 SDP Answer', 'info');
          break;

        case 'answer':
          await peerConnection.setRemoteDescription(new RTCSessionDescription({
            type: 'answer',
            sdp: msg.payload.sdp
          }));
          addLog('收到 SDP Answer', 'info');
          break;

        case 'candidate':
          try {
            await peerConnection.addIceCandidate(new RTCIceCandidate({
              candidate: msg.payload.candidate,
              sdpMid: msg.payload.sdpMid,
              sdpMLineIndex: msg.payload.sdpMLineIndex
            }));
          } catch (e) {
            console.error('Error adding ICE candidate:', e);
          }
          break;
      }
    };

    const sendSignalingMessage = (type, payload) => {
      if (wsSignaling && wsSignaling.readyState === WebSocket.OPEN) {
        wsSignaling.send(JSON.stringify({ type, payload }));
      }
    };

    const startLatencyMeasurement = () => {
      if (latencyInterval) clearInterval(latencyInterval);

      latencyInterval = setInterval(() => {
        if (peerConnection && peerConnection.getStats) {
          peerConnection.getStats().then(stats => {
            stats.forEach(report => {
              if (report.type === 'inbound-rtp' && report.mediaType === 'video') {
                if (report.jitter) {
                  latency.value = Math.round(report.jitter * 1000 + 50);
                }
              }
            });
          }).catch(() => {});
        }
      }, 1000);
    };

    const createMAVLinkCommand = (command, params = []) => {
      const payload = new Uint8Array(33);
      const view = new DataView(payload.buffer);

      for (let i = 0; i < 7; i++) {
        view.setFloat32(i * 4, params[i] || 0, true);
      }
      view.setUint16(28, command, true);
      view.setUint8(30, 1);
      view.setUint8(31, 0);
      view.setUint8(32, 0);

      const header = new Uint8Array(12);
      header[0] = 0xFD;
      header[1] = 33;
      header[2] = 0;
      header[3] = 0;
      header[4] = 0;
      header[5] = 0;
      header[6] = 0;
      header[7] = 1;
      header[8] = 76;

      const crc = crc16([...header.slice(1), ...payload]);
      const message = new Uint8Array([...header, ...payload, crc & 0xFF, (crc >> 8) & 0xFF]);

      return message;
    };

    const crc16 = (data) => {
      let crc = 0xFFFF;
      const poly = 0x1021;

      for (const byte of data) {
        for (let bit = 0; bit < 8; bit++) {
          const bit1 = (crc >> 15) & 1;
          const bit2 = (byte >> (7 - bit)) & 1;
          crc <<= 1;
          if (bit1 ^ bit2) {
            crc ^= poly;
          }
        }
      }

      return crc & 0xFFFF;
    };

    const sendMAVLinkCommand = (command, params = [], commandName = '') => {
      if (!wsMAVLink || wsMAVLink.readyState !== WebSocket.OPEN) {
        addLog('MAVLink 未连接', 'error');
        return;
      }

      const message = createMAVLinkCommand(command, params);
      wsMAVLink.send(message);
      addLog(`发送命令: ${commandName || command}`, 'success');
    };

    const sendArm = (arm) => {
      sendMAVLinkCommand(400, [arm ? 1 : 0, 0, 0, 0, 0, 0, 0], arm ? '解锁' : '上锁');
    };

    const sendTakeoff = () => {
      sendMAVLinkCommand(22, [0, 0, 0, 0, 0, 0, takeoffAltitude.value], `起飞 (${takeoffAltitude.value}m)`);
    };

    const sendLand = () => {
      sendMAVLinkCommand(21, [0, 0, 0, 0, 0, 0, 0], '降落');
    };

    const sendMode = (mode) => {
      const modeMap = {
        'GUIDED': 4,
        'LOITER': 5,
        'RTL': 6,
        'LAND': 9
      };
      const customMode = modeMap[mode] || 0;

      const payload = new Uint8Array(6);
      const view = new DataView(payload.buffer);
      view.setUint8(0, 1);
      view.setUint32(1, customMode, true);
      view.setUint8(5, 0);

      const header = new Uint8Array(12);
      header[0] = 0xFD;
      header[1] = 6;
      header[2] = 0;
      header[3] = 0;
      header[4] = 0;
      header[5] = 0;
      header[6] = 0;
      header[7] = 1;
      header[8] = 11;

      const crc = crc16([...header.slice(1), ...payload]);
      const message = new Uint8Array([...header, ...payload, crc & 0xFF, (crc >> 8) & 0xFF]);

      if (wsMAVLink && wsMAVLink.readyState === WebSocket.OPEN) {
        wsMAVLink.send(message);
        addLog(`切换模式: ${mode}`, 'success');
      }
    };

    const toggleRecording = () => {
      if (isRecording.value) {
        stopRecording();
      } else {
        startRecording();
      }
    };

    const startRecording = () => {
      if (!videoElement.value || !videoElement.value.srcObject) {
        addLog('没有可录制的视频流', 'error');
        return;
      }

      try {
        recordedChunks = [];
        const stream = videoElement.value.srcObject;
        
        const mimeTypes = [
          'video/webm;codecs=vp8,opus',
          'video/webm;codecs=vp9,opus',
          'video/webm;codecs=h264,opus',
          'video/webm'
        ];
        
        let selectedMimeType = 'video/webm';
        for (const mimeType of mimeTypes) {
          if (MediaRecorder.isTypeSupported(mimeType)) {
            selectedMimeType = mimeType;
            break;
          }
        }

        mediaRecorder = new MediaRecorder(stream, {
          mimeType: selectedMimeType,
          videoBitsPerSecond: 2_500_000
        });

        mediaRecorder.ondataavailable = (event) => {
          if (event.data && event.data.size > 0) {
            recordedChunks.push(event.data);
          }
        };

        mediaRecorder.onstop = async () => {
          await saveRecording();
        };

        mediaRecorder.start(1000);
        isRecording.value = true;
        recordingStartTime = Date.now();
        startRecordingTimer();
        addLog(`开始录制 (${selectedMimeType})`, 'success');
      } catch (error) {
        addLog(`录制失败: ${error.message}`, 'error');
        console.error('Recording error:', error);
      }
    };

    const stopRecording = () => {
      if (mediaRecorder && mediaRecorder.state !== 'inactive') {
        mediaRecorder.stop();
        isRecording.value = false;
        stopRecordingTimer();
        addLog('停止录制，正在保存...', 'info');
      }
    };

    const startRecordingTimer = () => {
      updateRecordingTime();
      recordingTimer = setInterval(updateRecordingTime, 1000);
    };

    const stopRecordingTimer = () => {
      if (recordingTimer) {
        clearInterval(recordingTimer);
        recordingTimer = null;
      }
      recordingTime.value = '00:00:00';
    };

    const updateRecordingTime = () => {
      if (recordingStartTime) {
        const elapsed = Math.floor((Date.now() - recordingStartTime) / 1000);
        const hours = Math.floor(elapsed / 3600).toString().padStart(2, '0');
        const minutes = Math.floor((elapsed % 3600) / 60).toString().padStart(2, '0');
        const seconds = (elapsed % 60).toString().padStart(2, '0');
        recordingTime.value = `${hours}:${minutes}:${seconds}`;
      }
    };

    const saveRecording = async () => {
      try {
        const blob = new Blob(recordedChunks, { type: 'video/webm' });
        const arrayBuffer = await blob.arrayBuffer();
        const uint8Array = new Uint8Array(arrayBuffer);
        
        const result = await ipcRenderer.invoke('save-recording', Array.from(uint8Array));
        
        if (result.success) {
          addLog(`录像已保存: ${result.filename} (${formatFileSize(result.size)})`, 'success');
          await refreshRecordings();
        } else {
          addLog(`保存失败: ${result.error}`, 'error');
        }
      } catch (error) {
        addLog(`保存失败: ${error.message}`, 'error');
        console.error('Save recording error:', error);
      }
    };

    const formatFileSize = (bytes) => {
      if (bytes === 0) return '0 B';
      const k = 1024;
      const sizes = ['B', 'KB', 'MB', 'GB'];
      const i = Math.floor(Math.log(bytes) / Math.log(k));
      return parseFloat((bytes / Math.pow(k, i)).toFixed(2)) + ' ' + sizes[i];
    };

    const refreshRecordings = async () => {
      try {
        const result = await ipcRenderer.invoke('get-recordings');
        recordings.value = result;
      } catch (error) {
        console.error('Refresh recordings error:', error);
      }
    };

    const deleteRecording = async (filename) => {
      if (confirm(`确定要删除录像: ${filename}?`)) {
        try {
          const result = await ipcRenderer.invoke('delete-recording', filename);
          if (result.success) {
            addLog('录像已删除', 'info');
            await refreshRecordings();
          } else {
            addLog(`删除失败: ${result.error}`, 'error');
          }
        } catch (error) {
          addLog(`删除失败: ${error.message}`, 'error');
        }
      }
    };

    const openRecordingsFolder = async () => {
      await ipcRenderer.invoke('open-recordings-folder');
      addLog('已打开录像文件夹', 'info');
    };

    const playRecording = (recording) => {
      currentRecording.value = recording;
      showPlayer.value = true;
      
      nextTick(() => {
        if (playerVideo.value) {
          playerVideo.value.src = `file://${recording.path}`;
          playerVideo.value.play().catch(e => {
            console.error('Playback error:', e);
            addLog('播放失败，尝试使用文件协议', 'warning');
            playerVideo.value.src = recording.path;
          });
        }
      });
    };

    const closePlayer = () => {
      if (playerVideo.value) {
        playerVideo.value.pause();
        playerVideo.value.src = '';
      }
      showPlayer.value = false;
      currentRecording.value = null;
    };

    onMounted(async () => {
      addLog('地面站已启动', 'info');
      addLog('请点击"连接"按钮开始', 'info');
      await refreshRecordings();
    });

    onUnmounted(() => {
      if (isRecording.value) {
        stopRecording();
      }
    });

    return {
      serverAddress,
      videoConnected,
      mavlinkConnected,
      connecting,
      takeoffAltitude,
      latency,
      latencyClass,
      videoElement,
      logs,
      connect,
      disconnect,
      sendArm,
      sendTakeoff,
      sendLand,
      sendMode,
      isRecording,
      recordingTime,
      recordings,
      showPlayer,
      currentRecording,
      playerVideo,
      toggleRecording,
      refreshRecordings,
      deleteRecording,
      openRecordingsFolder,
      playRecording,
      closePlayer
    };
  }
}).mount('#app');
