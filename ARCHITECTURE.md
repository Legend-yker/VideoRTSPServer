# VideoRTSPServer 架构总览

## 项目一句话描述

读取本地 H.264 裸流文件（`test.h264`），通过手写的 RTSP/RTP 协议栈，以 UDP 单播方式推流给 VLC 等客户端。平台：Windows / MSVC。

---

## 整体架构图

```
┌─────────────────────────────────────────────────────────────────┐
│                        VideoRTSPServer.exe                       │
│                                                                   │
│  main()                                                          │
│    │                                                             │
│    └─► RTSPServer                                                │
│          │                                                        │
│          ├─[TCP :554]─► 主接受线程 (EdoyunThread)               │
│          │                  │  accept() 新连接                   │
│          │                  │                                     │
│          │                  ▼                                     │
│          │         CEdoyunQueue<RTSPSession>                     │
│          │           (IOCP线程安全队列)                           │
│          │                  │  PopFront()                        │
│          │                  ▼                                     │
│          ├─► EdoyunThreadPool (10线程)                           │
│          │       │                                               │
│          │       │  ThreadSession()                              │
│          │       │                                               │
│          │       ▼                                               │
│          │   RTSPSession  ──TCP──►  客户端 (VLC等)              │
│          │   (RTSP握手)   ◄─TCP──                               │
│          │       │                                               │
│          │       │ PLAY命令触发回调                              │
│          │       ▼                                               │
│          ├─► UdpWorker()                                         │
│          │       │                                               │
│          │       ├─► MideaFile  (读 test.h264)                  │
│          │       │       │  ReadOneFrame()                       │
│          │       │       │  逐NALU帧输出                         │
│          │       │       ▼                                       │
│          │       └─► RTPHelper  ──UDP:55000──►  客户端          │
│          │               │  SendMediaFrame()                     │
│          │               │  大帧: FU-A分片封包                   │
│          │               │  小帧: 直接封包                       │
│          │               │  Sleep(1000/30) 限速                  │
│          │               ▼                                       │
│          │           ESocket(UDP)                                │
│          │           sendto() ──────────────────────────────►   │
│          │                                                        │
│          └─[静态] SocketIniter  (WSAStartup/WSACleanup RAII)    │
└─────────────────────────────────────────────────────────────────┘
```

---

## RTSP 握手时序

```
客户端 (VLC)                          RTSPServer
    │                                      │
    │──── OPTIONS rtsp://... RTSP/1.0 ───►│
    │◄─── 200 OK / Public: OPTIONS,...  ───│
    │                                      │
    │──── DESCRIBE rtsp://... RTSP/1.0 ──►│
    │◄─── 200 OK / SDP(H264/90000,24fps) ─│
    │                                      │
    │──── SETUP .../track0 RTSP/1.0 ─────►│
    │     Transport: client_port=A-B       │
    │◄─── 200 OK / server_port=55000-55001─│
    │     Session: <uuid>                  │
    │                                      │
    │──── PLAY rtsp://... RTSP/1.0 ──────►│
    │◄─── 200 OK ──────────────────────── │
    │                                      │
    │◄═══ RTP/UDP (H264帧流) ════════════ │  ← 触发 UdpWorker
    │                                      │
    │──── TEARDOWN ... RTSP/1.0 ─────────►│
    │◄─── 200 OK ──────────────────────── │
```

---

## 模块依赖关系

```
VideoRTSPServer.cpp
        │
        ▼
   RTSPServer.h/.cpp
        │
        ├──► Socket.h          (ESocket / EAddress / SocketIniter)
        │         └──► base.h  (EBuffer)
        │
        ├──► EdoyunThread.h    (EdoyunThread / EdoyunThreadPool / ThreadWorker)
        │
        ├──► CEdoyunQueue.h    (CEdoyunQueue / EdoyunSendQueue — IOCP实现)
        │         └──► EdoyunThread.h
        │
        ├──► RTPHelper.h/.cpp  (RTPHeader / RTPFrame / RTPHelper)
        │         └──► Socket.h
        │
        └──► MideaFile.h/.cpp  (MideaFile — H264 Annex B帧读取)
                  └──► base.h
```

---

## 关键数据结构

| 类 | 职责 | 关键字段 |
|---|---|---|
| `EBuffer` | 二进制/文本通用缓冲区 | 继承 `std::string`，支持流式 `<<`、隐式指针转换 |
| `ESocket` | 引用计数套接字 | `shared_ptr<Socket>`，封装 Bind/Listen/Accept/Send/Recv |
| `EAddress` | 网络地址 | `sockaddr_in` + IP字符串 + 端口号 |
| `RTSPRequest` | 客户端请求 | method(-1~4)、url、seq、client_port[2]、session |
| `RTSPReply` | 服务端响应 | method、sdp、options、client/server port[2]、session |
| `RTSPSession` | 单客户端会话 | ESocket(TCP)、会话ID(UUID)、RTP端口 |
| `RTPHeader` | RTP固定头 | version=2、pytype=96、serial、timestamp、ssrc |
| `RTPFrame` | RTP数据帧 | RTPHeader + EBuffer(payload) |
| `CEdoyunQueue<T>` | IOCP线程安全队列 | IOCP完成端口、`list<T>`、原子锁 |
| `EdoyunThreadPool` | 固定线程池 | `vector<EdoyunThread*>`、mutex |

---

## 线程模型

```
主线程 (main)
  └─ getchar() 阻塞等待退出

主接受线程 (m_threadMain / EdoyunThread)
  └─ 循环 accept() → PushBack(session) → DispatchWorker()

线程池 (m_pool / EdoyunThreadPool, 10线程)
  └─ 每线程: PopFront(session) → PickRequestAndReply()
               └─ PLAY时: UdpWorker() 在同一线程内同步推流

IOCP调度线程 (CEdoyunQueue内部, 1线程)
  └─ 处理队列的 Push/Pop/Size/Clear 操作
```

---

## 已知限制

| 问题 | 说明 |
|---|---|
| `GetClientUDPAddress()` 使用 `getsockname` | 应为 `getpeername`，导致推流目标IP为服务器自身IP，仅本地测试可用 |
| 推流阻塞线程池线程 | `UdpWorker` 在线程池线程内同步阻塞推流，期间该线程不可复用 |
| 单流单客户端 | 无多路复用，第二个客户端 PLAY 时若线程池全忙则被丢弃 |
| 仅支持 H.264 | `MideaFile` 仅实现 `type=96(H264)` 分支 |
| 固定推流帧率 | `Sleep(1000/30)` 硬编码约30fps，与 SDP 声明的24fps不一致 |
