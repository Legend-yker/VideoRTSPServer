#pragma once
#include <WinSock2.h>
#include <memory>
#include "base.h"

#pragma warning(disable:6031)
#pragma comment(lib, "ws2_32.lib")

// SOCKET句柄的RAII包装：构造时创建socket，析构时自动closesocket
class Socket
{
public:
	// bIsTcp=true创建TCP流套接字，false创建UDP数据报套接字
	Socket(bool bIsTcp = true) {
		m_sock = INVALID_SOCKET;
		if (bIsTcp) {
			m_sock = socket(PF_INET, SOCK_STREAM, 0);
		}
		else {
			m_sock = socket(PF_INET, SOCK_DGRAM, 0);
		}
	}
	// 接管已有SOCKET句柄
	Socket(SOCKET s) {
		m_sock = s;
	}
	// 关闭套接字（幂等）
	void Close() {
		if (m_sock != INVALID_SOCKET) {
			SOCKET temp = m_sock;
			m_sock = INVALID_SOCKET;
			closesocket(temp);
		}
	}
	operator SOCKET() {
		return m_sock;
	}
	~Socket() {
		Close();
	}
private:
	SOCKET m_sock;
};

// 网络地址封装：同时维护字符串IP、端口号和sockaddr_in结构，方便Socket API调用
class EAddress
{
public:
	// 默认构造：地址清零，family=AF_INET
	EAddress() {
		m_port = -1;
		memset(&m_addr, 0, sizeof(m_addr));
		m_addr.sin_family = AF_INET;
	}

	// 用IP字符串和端口号构造，同步填充sockaddr_in
	EAddress(const std::string& ip, short port) {
		m_ip = ip;
		m_port = port;
		m_addr.sin_port = htons(port);
		m_addr.sin_addr.s_addr = inet_addr(ip.c_str());
	}

	EAddress(const EAddress& addr) {
		m_ip = addr.m_ip;
		m_port = addr.m_port;
		memcpy(&m_addr, &addr.m_addr, sizeof(sockaddr_in));
	}

	EAddress& operator=(const EAddress& addr) {
		if (this != &addr) {
			m_ip = addr.m_ip;
			m_port = addr.m_port;
			memcpy(&m_addr, &addr.m_addr, sizeof(sockaddr_in));
		}
		return *this;
	}

	// 仅更新端口号（保留已有IP），用于SETUP后替换RTP端口
	EAddress& operator=(short port) {
		m_port = (unsigned short)port;
		m_addr.sin_port = htons(port);
		return *this;
	}

	~EAddress() {}

	// 同时更新IP字符串、端口号和sockaddr_in
	void Update(const std::string& ip, short port) {
		m_ip = ip;
		m_port = port;
		m_addr.sin_port = htons(port);
		m_addr.sin_addr.s_addr = inet_addr(ip.c_str());
	}

	operator const sockaddr* () const {
		return (sockaddr*)&m_addr;
	}

	operator sockaddr* () {
		return (sockaddr*)&m_addr;
	}

	operator sockaddr_in* () {
		return &m_addr;
	}

	int size()const { return sizeof(sockaddr_in); }

	const std::string Ip() const {
		return m_ip;
	}

	unsigned short Port()const {
		return m_port;
	}

	// 从sockaddr_in.sin_addr同步刷新字符串IP（getsockname/getpeername后调用）
	void Fresh() {
		m_ip = inet_ntoa(m_addr.sin_addr);
	}
private:
	std::string m_ip;
	unsigned short m_port;
	sockaddr_in m_addr;
};

// 引用计数的套接字封装：shared_ptr管理底层Socket，支持安全拷贝和跨线程传递
class ESocket
{
public:
	// 创建新套接字（TCP或UDP）
	ESocket(bool isTcp = true)
		:m_socket(new Socket(isTcp)),
		m_istcp(isTcp)
	{}
	// 共享底层Socket句柄（浅拷贝，引用计数+1）
	ESocket(const ESocket& sock)
		:m_socket(sock.m_socket),
		m_istcp(sock.m_istcp)
	{}
	// 接管已有SOCKET句柄
	ESocket(SOCKET sock, bool isTcp) :
		m_socket(new Socket(sock)),
		m_istcp(isTcp)
	{}

	ESocket& operator=(const ESocket& sock) {
		if (this != &sock)m_socket = sock.m_socket;
		return *this;
	}
	~ESocket() {
		m_socket.reset();
	}

	operator SOCKET() const {
		return *m_socket;
	}

	// 绑定本地地址（若socket已释放则重新创建）
	int Bind(const EAddress& addr) {
		if (m_socket == nullptr) {
			m_socket.reset(new Socket(m_istcp));
		}
		return bind(*m_socket, addr, addr.size());
	}

	// 开始监听，backlog默认5
	int Listen(int backlog = 5) {
		return listen(*m_socket, backlog);
	}

	// 阻塞等待并接受一个新TCP连接，返回对应的ESocket
	ESocket Accept(EAddress& addr) {
		int len = addr.size();
		if (m_socket == nullptr)return ESocket(INVALID_SOCKET, true);
		SOCKET server = *m_socket;
		if (server == INVALID_SOCKET)return ESocket(INVALID_SOCKET, true);
		SOCKET s = accept(server, addr, &len);
		return ESocket(s, m_istcp);
	}

	// 连接到远端地址
	int Connect(const EAddress& addr) {
		return connect(*m_socket, addr, addr.size());
	}

	// 接收数据到buffer（buffer.size()决定最大接收字节数）
	int Recv(EBuffer& buffer) {
		return recv(*m_socket, buffer, buffer.size(), 0);
	}

	// 循环发送直到buffer全部写出，返回实际发送字节数
	int Send(const EBuffer& buffer) {
		printf("send(%d):[%s]\r\n", buffer.size(), (char*)buffer);
		int index = 0;
		char* pData = buffer;
		while (index < (int)buffer.size()) {
			int ret = send(*m_socket, pData + index, buffer.size() - index, 0);
			if (ret < 0)return ret;
			if (ret == 0)break;
			index += ret;
		}
		return index;
	}

	// 释放底层Socket（引用计数归零时自动closesocket）
	void Close() {
		m_socket.reset();
	}

private:
	std::shared_ptr<Socket> m_socket;
	bool m_istcp;
};

// WSAStartup/WSACleanup的RAII对象：作为静态成员确保程序生命周期内Winsock有效
class SocketIniter
{
public:
	SocketIniter() {
		WSADATA wsa;
		WSAStartup(MAKEWORD(2, 2), &wsa);
	}
	~SocketIniter() {
		WSACleanup();
	}
};
