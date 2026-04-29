#pragma once
#include "base.h"
#include "Socket.h"

// RTP固定头部：按RFC 3550规范定义各位域字段，使用位域保证内存布局正确
class RTPHeader
{
public:
	unsigned short csrccount : 4;  // CSRC计数
	unsigned short extension : 1;  // 扩展标志
	unsigned short padding : 1;    // 填充标志
	unsigned short version : 2;    // 版本号，固定为2
	unsigned short pytype : 7;     // 载荷类型（96=H264动态）
	unsigned short mark : 1;       // 标记位
	unsigned short serial;         // 序列号，每发一包递增
	unsigned timestamp;            // 时间戳，H264按90000Hz时钟递增
	unsigned ssrc;                 // 同步源标识符
	unsigned csrc[15];             // CSRC列表（最多15个）
public:
	// 默认构造：version=2，pytype=96，ssrc=固定值，其余清零
	RTPHeader();
	RTPHeader(const RTPHeader& header);
	RTPHeader& operator=(const RTPHeader& header);
	// 转换为网络字节序的二进制缓冲区，用于拼接RTP报文
	operator EBuffer();
};

// RTP数据帧：由固定头部和载荷组成，可整体转为字节流发送
class RTPFrame
{
public:
	RTPHeader m_head;   // RTP头部
	EBuffer m_pyload;   // 载荷数据（NALU或FU-A分片）
	// 将Header+Payload拼接为完整的可发送字节流
	operator EBuffer();
};

// RTP封包与发送工具：负责H.264帧的分片/封包，并通过UDP发出
class RTPHelper
{
public:
	// 构造：创建UDP套接字并绑定服务端RTP端口55000
	RTPHelper() :timestamp(0), m_udp(false) {
		m_udp.Bind(EAddress("0.0.0.0", (short)55000));
	}
	~RTPHelper() {}
	// 发送一帧H.264数据：超过1300字节按FU-A分片，否则直接封包，按帧率限速
	int SendMediaFrame(RTPFrame& rtpframe, EBuffer& frame, const EAddress& client);
private:
	// 检测H.264 Annex B起始码长度（3字节或4字节）
	int GetFrameSepSize(EBuffer& frame);
	// 将一个完整RTP帧通过UDP sendto发送给客户端
	int SendFrame(const EBuffer& frame, const EAddress& client);
	DWORD timestamp;   // 当前RTP时间戳（发送时写入帧头）
	ESocket m_udp;     // UDP发送套接字，绑定本地55000端口
};
