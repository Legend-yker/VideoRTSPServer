#include "RTSPServer.h"
#include <rpc.h>
#pragma comment(lib, "rpcrt4.lib")

SocketIniter RTSPServer::m_initer;

// 绑定指定IP和端口，开始监听TCP连接（默认 0.0.0.0:554）
int RTSPServer::Init(const std::string& strIP, short port)
{
	m_addr.Update(strIP, port);
	m_socket.Bind(m_addr);
	m_socket.Listen();
	return 0;
}

// 启动主接受线程和线程池，使服务器开始处理客户端连接
int RTSPServer::Invoke()
{
	m_threadMain.Start();
	m_pool.Invoke();
	return 0;
}

// 关闭监听套接字并停止主线程与线程池
void RTSPServer::Stop()
{
	m_socket.Close();
	m_threadMain.Stop();
	m_pool.Stop();
}

// 析构时自动调用Stop，确保资源释放
RTSPServer::~RTSPServer()
{
	Stop();
}

// 主线程循环：阻塞等待新TCP连接，接受后封装为RTSPSession入队，并派发线程池处理
int RTSPServer::threadWorker()
{
	EAddress client_addr;
	ESocket client = m_socket.Accept(client_addr);
	if (client != INVALID_SOCKET) {
		RTSPSession session(client);
		m_lstSession.PushBack(session);
		m_pool.DispatchWorker(ThreadWorker(this, (FUNCTYPE)&RTSPServer::ThreadSession));
	}
	return 0;
}

// 线程池工作函数：从会话队列取出一个RTSPSession，完成完整RTSP交互流程
int RTSPServer::ThreadSession()
{
	RTSPSession session;
	if (m_lstSession.PopFront(session)) {
		int ret = session.PickRequestAndReply(RTSPServer::PlayCallBack, this);
		return ret;
	}
	return -1;
}

// PLAY命令触发的静态回调：将实际推流工作转发给UdpWorker
void RTSPServer::PlayCallBack(RTSPServer* thiz, RTSPSession& session)
{
	thiz->UdpWorker(session.GetClientUDPAddress());
}

// 逐帧读取H.264文件并通过RTP/UDP推送给客户端，直到文件读完
void RTSPServer::UdpWorker(const EAddress& client)
{
	EBuffer frame = m_h264.ReadOneFrame();
	RTPFrame rtp;
	while (frame.size() > 0) {
		m_helper.SendMediaFrame(rtp, frame, client);
		frame = m_h264.ReadOneFrame();
	}
}

// 默认构造：用Windows UUID生成唯一8字符会话ID，端口初始化为-1
RTSPSession::RTSPSession()
{
	m_port = -1;
	UUID uuid;
	UuidCreate(&uuid);
	m_id.resize(8);
	snprintf((char*)m_id.c_str(), m_id.size(), "%u%u", uuid.Data1, uuid.Data2);
}

// 带客户端套接字构造：保存socket句柄，同时生成唯一会话ID
RTSPSession::RTSPSession(const ESocket& client)
	:m_client(client)
{
	UUID uuid;
	UuidCreate(&uuid);
	m_id.resize(8);
	snprintf((char*)m_id.c_str(), m_id.size(), "%u%u", uuid.Data1, uuid.Data2);
	m_port = -1;
}

// 拷贝构造：复制ID、套接字和端口
RTSPSession::RTSPSession(const RTSPSession& session)
{
	m_id = session.m_id;
	m_client = session.m_client;
	m_port = session.m_port;
}

// 赋值运算符：安全复制会话字段
RTSPSession& RTSPSession::operator=(const RTSPSession& session)
{
	if (this != &session) {
		m_id = session.m_id;
		m_client = session.m_client;
		m_port = session.m_port;
	}
	return *this;
}

// 主交互循环：持续接收RTSP请求并回复，收到PLAY时触发推流回调，连接断开时退出
int RTSPSession::PickRequestAndReply(RTSPPLAYCB cb, RTSPServer* thiz)
{
	int ret = -1;
	do {
		EBuffer buffer = Pick();
		if (buffer.size() <= 0)return -1;
		RTSPRequest req = AnalyseRequest(buffer);
		if (req.method() < 0) {
			TRACE("buffer[%s]\r\n", (char*)buffer);
			return -2;
		}
		RTSPReply rep = Reply(req);
		ret = m_client.Send(rep.toBuffer());
		if (req.method() == 2) {
			m_port = (short)atoi(req.port());
		}
		if (req.method() == 3) {
			cb(thiz, *this);
		}
	} while (ret >= 0);
	if (ret < 0)return ret;
	return 0;
}

// 从本地TCP套接字地址和SETUP协商的端口构造客户端RTP接收地址
EAddress RTSPSession::GetClientUDPAddress() const
{
	EAddress addr;
	int len = addr.size();
	getsockname(m_client, addr, &len);
	addr.Fresh();
	addr = m_port;
	return addr;
}

// 从缓冲区头部截取一行（含\n），剩余内容留在buffer中
EBuffer RTSPSession::PickOneLine(EBuffer& buffer)
{
	if (buffer.size() <= 0)return EBuffer();
	EBuffer result, temp;
	int i = 0;
	for (; i < (int)buffer.size(); i++) {
		result += buffer.at(i);
		if (buffer.at(i) == '\n')break;
	}
	temp = i + 1 + (char*)buffer;
	buffer = temp;
	return result;
}

// 从TCP连接逐字节接收数据，直到遇到RTSP请求结束标志 \r\n\r\n
EBuffer RTSPSession::Pick()
{
	EBuffer result;
	int ret = 1;
	EBuffer buf(1);
	while (ret > 0) {
		buf.Zero();
		ret = m_client.Recv(buf);
		if (ret > 0) {
			result += buf;
			if (result.size() >= 4) {
				UINT val = *(UINT*)(result.size() - 4 + (char*)result);
				if (val == *(UINT*)"\r\n\r\n") {
					break;
				}
			}
		}
	}
	return result;
}

// 解析RTSP请求文本，提取Method/URL/CSeq/Transport/Session等字段，填充RTSPRequest
RTSPRequest RTSPSession::AnalyseRequest(const EBuffer& buffer)
{
	TRACE("<%s>\r\n", (char*)buffer);
	RTSPRequest request;
	if (buffer.size() <= 0)return request;
	EBuffer data = buffer;
	EBuffer line = PickOneLine(data);
	EBuffer method(32), url(1024), version(16), seq(64);
	if (sscanf(line, "%s %s %s\r\n", (char*)method, (char*)url, (char*)version) < 3) {
		TRACE("Error at :[%s]\r\n", (char*)line);
		return request;
	}
	line = PickOneLine(data);
	if (sscanf(line, "CSeq: %s\r\n", (char*)seq) < 1) {
		TRACE("Error at :[%s]\r\n", (char*)line);
		return request;
	}
	request.SetMethod(method);
	request.SetUrl(url);
	request.SetSequence(seq);
	if ((strcmp(method, "OPTIONS") == 0) || (strcmp(method, "DESCRIBE") == 0)) {
		return request;
	}
	else if (strcmp(method, "SETUP") == 0) {
		do {
			line = PickOneLine(data);
			if (strstr((const char*)line, "client_port=") == NULL)continue;
			break;
		} while (line.size() > 0);
		int port[2] = { 0,0 };
		if (sscanf(line, "Transport: RTP/AVP;unicast;client_port=%d-%d\r\n", port, port + 1) == 2) {
			request.SetClientPort(port);
			return request;
		}
	}
	else if ((strcmp(method, "PLAY") == 0) || (strcmp(method, "TEARDOWN") == 0)) {
		line = PickOneLine(data);
		EBuffer session(64);
		if (sscanf(line, "Session: %s\r\n", (char*)session) == 1) {
			request.SetSession(session);
			return request;
		}
	}
	return request;
}

// 根据请求方法构建RTSP响应：OPTIONS返回支持列表，DESCRIBE返回SDP，SETUP协商端口，PLAY/TEARDOWN确认
RTSPReply RTSPSession::Reply(const RTSPRequest& request)
{
	RTSPReply reply;
	reply.SetSequence(request.sequence());
	if (request.session().size() > 0) {
		reply.SetSession(request.session());
	}
	else {
		reply.SetSession(m_id);
	}
	reply.SetMethod(request.method());
	switch (request.method())
	{
	case 0://OPTIONS
		reply.SetOptions("Public: OPTIONS, DESCRIBE, SETUP, PLAY, TEARDOWN\r\n");
		break;
	case 1://DESCRIBE
	{
		EBuffer sdp;
		sdp << "v=0\r\n";
		sdp << "o=- " << (char*)m_id << " 1 IN IP4 127.0.0.1\r\n";
		sdp << "t=0 0\r\n" << "a=control:*\r\n" << "m=video 0 RTP/AVP 96\r\n";
		sdp << "a=framerate:24\r\n";
		sdp << "a=rtpmap:96 H264/90000\r\n" << "a=control:track0\r\n";
		reply.SetSdp(sdp);
	}
	break;
	case 2://SETUP
		reply.SetClientPort(request.port(), request.port(1));
		reply.SetServerPort("55000", "55001");
		reply.SetSession(m_id);
		break;
	case 3://PLAY
	case 4://TEARDOWN
		break;
	}
	return reply;
}

// RTSPRequest默认构造：method置为-1表示尚未解析
RTSPRequest::RTSPRequest()
{
	m_method = -1;
}

// RTSPRequest拷贝构造
RTSPRequest::RTSPRequest(const RTSPRequest& protocol)
{
	m_method = protocol.m_method;
	m_url = protocol.m_url;
	m_session = protocol.m_session;
	m_seq = protocol.m_seq;
	m_client_port[0] = protocol.m_client_port[0];
	m_client_port[1] = protocol.m_client_port[1];
}

// RTSPRequest赋值运算符
RTSPRequest& RTSPRequest::operator=(const RTSPRequest& protocol)
{
	if (this != &protocol) {
		m_method = protocol.m_method;
		m_url = protocol.m_url;
		m_session = protocol.m_session;
		m_seq = protocol.m_seq;
		m_client_port[0] = protocol.m_client_port[0];
		m_client_port[1] = protocol.m_client_port[1];
	}
	return *this;
}

// 将方法字符串（"OPTIONS"等）映射为整数枚举（0~4），不匹配则保持-1
void RTSPRequest::SetMethod(const EBuffer& method)
{
	if (strcmp(method, "OPTIONS") == 0)m_method = 0;
	else if (strcmp(method, "DESCRIBE") == 0)m_method = 1;
	else if (strcmp(method, "SETUP") == 0)m_method = 2;
	else if (strcmp(method, "PLAY") == 0)m_method = 3;
	else if (strcmp(method, "TEARDOWN") == 0)m_method = 4;
}

// 设置请求目标URL
void RTSPRequest::SetUrl(const EBuffer& url)
{
	m_url = (char*)url;
}

// 设置CSeq序列号，用于请求与响应的对应匹配
void RTSPRequest::SetSequence(const EBuffer& seq)
{
	m_seq = (char*)seq;
}

// 设置客户端RTP/RTCP端口对（ports[0]=RTP, ports[1]=RTCP）
void RTSPRequest::SetClientPort(int ports[])
{
	m_client_port[0] << ports[0];
	m_client_port[1] << ports[1];
}

// 设置会话ID字符串
void RTSPRequest::SetSession(const EBuffer& session)
{
	m_session = (char*)session;
}

// RTSPReply默认构造：method置为-1
RTSPReply::RTSPReply()
{
	m_method = -1;
}

// RTSPReply拷贝构造
RTSPReply::RTSPReply(const RTSPReply& protocol)
{
	m_method = protocol.m_method;
	m_client_port[0] = protocol.m_client_port[0];
	m_client_port[1] = protocol.m_client_port[1];
	m_server_port[0] = protocol.m_server_port[0];
	m_server_port[1] = protocol.m_server_port[1];
	m_sdp = protocol.m_sdp;
	m_options = protocol.m_options;
	m_session = protocol.m_session;
	m_seq = protocol.m_seq;
}

// RTSPReply赋值运算符
RTSPReply& RTSPReply::operator=(const RTSPReply& protocol)
{
	if (this != &protocol) {
		m_method = protocol.m_method;
		m_client_port[0] = protocol.m_client_port[0];
		m_client_port[1] = protocol.m_client_port[1];
		m_server_port[0] = protocol.m_server_port[0];
		m_server_port[1] = protocol.m_server_port[1];
		m_sdp = protocol.m_sdp;
		m_options = protocol.m_options;
		m_session = protocol.m_session;
		m_seq = protocol.m_seq;
	}
	return *this;
}

// 将RTSPReply序列化为符合RTSP/1.0规范的文本字节流，用于通过TCP发送给客户端
EBuffer RTSPReply::toBuffer()
{
	EBuffer result;
	result << "RTSP/1.0 200 OK\r\n" << "CSeq: " << m_seq << "\r\n";
	switch (m_method)
	{
	case 0://OPTIONS
		result << "Public: OPTIONS, DESCRIBE, SETUP, PLAY, TEARDOWN\r\n\r\n";
		break;
	case 1://DESCRIBE
		result << "Content-Base: 127.0.0.1\r\n";
		result << "Content-type: application/sdp\r\n";
		result << "Content-length: " << m_sdp.size() << "\r\n\r\n";
		result << (char*)m_sdp;
		break;
	case 2://SETUP
		result << "Transport: RTP/AVP;unicast;client_port=" << m_client_port[0] << "-" << m_client_port[1];
		result << ";server_port=" << m_server_port[0] << "-" << m_server_port[1] << "\r\n";
		result << "Session: " << (char*)m_session << "\r\n\r\n";
		break;
	case 3://PLAY
		result << "Range: npt=0.000-\r\n";
		result << "Session: " << (char*)m_session << "\r\n\r\n";
		break;
	case 4://TEARDOWN
		result << "Session: " << (char*)m_session << "\r\n\r\n";
		break;
	}
	return result;
}

// 设置响应对应的方法类型
void RTSPReply::SetMethod(int method)
{
	m_method = method;
}

// 设置OPTIONS响应的支持方法列表字符串
void RTSPReply::SetOptions(const EBuffer& options)
{
	m_options = options;
}

// 设置响应CSeq，与请求的CSeq对应
void RTSPReply::SetSequence(const EBuffer& seq)
{
	m_seq = seq;
}

// 设置DESCRIBE响应携带的SDP会话描述内容
void RTSPReply::SetSdp(const EBuffer& sdp)
{
	m_sdp = sdp;
}

// 从字符串解析并保存客户端RTP/RTCP端口
void RTSPReply::SetClientPort(const EBuffer& port0, const EBuffer& port1)
{
	port0 >> m_client_port[0];
	port1 >> m_client_port[1];
}

// 设置服务端RTP/RTCP端口（固定为55000/55001）
void RTSPReply::SetServerPort(const EBuffer& port0, const EBuffer& port1)
{
	port0 >> m_server_port[0];
	port1 >> m_server_port[1];
}

// 设置响应中的会话ID
void RTSPReply::SetSession(const EBuffer& session)
{
	m_session = session;
}
