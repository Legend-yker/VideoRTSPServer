#pragma once
#include "Socket.h"
#include "CEdoyunQueue.h"
#include "EdoyunThread.h"
#include "RTPHelper.h"
#include "MideaFile.h"
#include <string>
#include <map>

// RTSP请求对象：封装一次客户端请求的方法、URL、序列号、端口、会话ID
class RTSPRequest {
public:
	RTSPRequest();
	RTSPRequest(const RTSPRequest& protocol);
	RTSPRequest& operator=(const RTSPRequest& protocol);
	~RTSPRequest() { m_method = -1; }
	// 将方法字符串转换为整数枚举（0=OPTIONS 1=DESCRIBE 2=SETUP 3=PLAY 4=TEARDOWN）
	void SetMethod(const EBuffer& method);
	// 设置请求目标URL
	void SetUrl(const EBuffer& url);
	// 设置CSeq序列号
	void SetSequence(const EBuffer& seq);
	// 设置客户端RTP/RTCP端口对
	void SetClientPort(int ports[]);
	// 设置会话ID
	void SetSession(const EBuffer& session);
	int method() const { return m_method; }
	const EBuffer& url() const { return m_url; }
	const EBuffer& session() const { return m_session; }
	const EBuffer& sequence() const { return m_seq; }
	// index=0返回RTP端口，index=1返回RTCP端口
	const EBuffer& port(int index = 0) const { return index ? m_client_port[1] : m_client_port[0]; }
private:
	int m_method;//-1初始化 0 OPTIONS 1 DESCRIBE 2 SETUP 3 PLAY 4 TEARDOWN
	EBuffer m_url;
	EBuffer m_session;
	EBuffer m_seq;
	EBuffer m_client_port[2];
};

// RTSP响应对象：根据方法类型携带不同响应字段，可序列化为标准RTSP文本
class RTSPReply {
public:
	RTSPReply();
	RTSPReply(const RTSPReply& protocol);
	RTSPReply& operator=(const RTSPReply& protocol);
	~RTSPReply() {}
	// 序列化为符合RTSP/1.0规范的字节流，直接通过TCP发送给客户端
	EBuffer toBuffer();
	void SetMethod(int method);
	void SetOptions(const EBuffer& options);
	void SetSequence(const EBuffer& seq);
	void SetSdp(const EBuffer& sdp);
	void SetClientPort(const EBuffer& port0, const EBuffer& port1);
	void SetServerPort(const EBuffer& port0, const EBuffer& port1);
	void SetSession(const EBuffer& session);
private:
	int m_method;//0 OPTIONS 1 DESCRIBE 2 SETUP 3 PLAY 4 TEARDOWN
	int m_client_port[2];
	int m_server_port[2];
	EBuffer m_sdp;
	EBuffer m_options;
	EBuffer m_session;
	EBuffer m_seq;
};

class RTSPSession;
class RTSPServer;
// PLAY命令触发时的回调函数类型，由RTSPServer::PlayCallBack实现
typedef void (*RTSPPLAYCB)(RTSPServer* thiz, RTSPSession& session);

// RTSP会话：管理单个客户端的TCP连接，完成OPTIONS→DESCRIBE→SETUP→PLAY握手
class RTSPSession
{
public:
	RTSPSession();
	RTSPSession(const ESocket& client);
	RTSPSession(const RTSPSession& session);
	RTSPSession& operator=(const RTSPSession& session);
	~RTSPSession() {}
	// 主交互循环：持续解析请求并回复，PLAY时触发推流回调
	int PickRequestAndReply(RTSPPLAYCB cb, RTSPServer* thiz);
	// 返回客户端用于接收RTP数据的UDP地址（IP+SETUP协商端口）
	EAddress GetClientUDPAddress()const;
private:
	// 从缓冲区截取一行（至\n），剩余内容保留在buffer
	EBuffer PickOneLine(EBuffer& buffer);
	// 逐字节从TCP接收数据直到遇到\r\n\r\n
	EBuffer Pick();
	// 解析RTSP请求文本，提取各字段填充RTSPRequest
	RTSPRequest AnalyseRequest(const EBuffer& buffer);
	// 根据请求方法构建对应的RTSP响应对象
	RTSPReply Reply(const RTSPRequest& request);

private:
	EBuffer m_id;       // 唯一会话ID（UUID生成）
	ESocket m_client;   // 客户端TCP连接套接字
	short m_port;       // 客户端SETUP协商的RTP接收端口
};


// RTSP服务器：监听554端口，接受多客户端连接，通过线程池处理会话，推流H.264文件
class RTSPServer :public ThreadFuncBase
{
public:
	// 构造：初始化TCP监听socket、10线程池、打开H.264源文件
	RTSPServer()
		:m_socket(true), m_status(0), m_pool(10)
	{
		m_threadMain.UpdateWorker(ThreadWorker(this, (FUNCTYPE)&RTSPServer::threadWorker));
		m_h264.Open("./test.h264");
	}
	// 绑定IP和端口（默认0.0.0.0:554），开始监听
	int Init(const std::string& strIP = "0.0.0.0", short port = 554);
	// 启动接受线程和线程池
	int Invoke();
	// 停止所有线程并关闭套接字
	void Stop();
	~RTSPServer();
protected:
	// 主线程工作函数：accept新连接入队，派发线程池处理
	int threadWorker();
	// 线程池工作函数：取出会话执行完整RTSP交互
	int ThreadSession();
	// PLAY触发的静态回调，转发至UdpWorker进行推流
	static void PlayCallBack(RTSPServer* thiz, RTSPSession& session);
	// 逐帧读取H.264文件并通过RTP/UDP发送给指定客户端地址
	void UdpWorker(const EAddress& client);
private:
	static SocketIniter m_initer; // 负责WSAStartup/WSACleanup的RAII对象
	ESocket m_socket;             // 服务端TCP监听套接字
	EAddress m_addr;              // 服务端监听地址
	int m_status;                 // 0未初始化 1已初始化 2运行中 3关闭
	EdoyunThread m_threadMain;    // 主接受线程
	EdoyunThreadPool m_pool;      // 10线程的工作线程池
	CEdoyunQueue<RTSPSession> m_lstSession; // 线程安全的会话队列（IOCP实现）
	RTPHelper m_helper;           // RTP封包与UDP发送工具
	MideaFile m_h264;             // H.264裸流文件读取器
};
