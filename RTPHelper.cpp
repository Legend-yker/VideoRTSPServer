#include "RTPHelper.h"
#include <Windows.h>
#define RTP_MAX_SIZE 1300

// 发送一个H.264 NALU帧：帧超过1300字节时按FU-A规则分片，小帧直接封包，最后按帧率限速
int RTPHelper::SendMediaFrame(RTPFrame& rtpframe, EBuffer& frame, const EAddress& client)
{
	size_t frame_size = frame.size();
	int sepsize = GetFrameSepSize(frame);
	frame_size -= sepsize;
	BYTE* pFrame = sepsize + (BYTE*)frame;
	if (frame_size > RTP_MAX_SIZE) {//分片
		BYTE nalu = pFrame[0] & 0x1F;
		size_t restsize = frame_size % RTP_MAX_SIZE;
		size_t count = frame_size / RTP_MAX_SIZE;
		for (size_t i = 0; i < count; i++) {
			rtpframe.m_pyload.resize(RTP_MAX_SIZE + 2);
			((BYTE*)rtpframe.m_pyload)[0] = 0x60 | 28;//FU indicator: NRI=3, type=28(FU-A)
			((BYTE*)rtpframe.m_pyload)[1] = nalu;
			if (i == 0)
				((BYTE*)rtpframe.m_pyload)[1] |= 0x80;//FU header: 起始分片标志
			else if ((restsize == 0) && (i == count - 1))
				((BYTE*)rtpframe.m_pyload)[1] |= 0x40;//FU header: 结束分片标志
			memcpy(2 + (BYTE*)rtpframe.m_pyload, pFrame + RTP_MAX_SIZE * i + 1, RTP_MAX_SIZE);
			SendFrame(rtpframe, client);
			rtpframe.m_head.serial++;
		}
		if (restsize > 0) {
			//发送尾部剩余分片
			rtpframe.m_pyload.resize(restsize + 2);
			((BYTE*)rtpframe.m_pyload)[0] = 0x60 | 28;
			((BYTE*)rtpframe.m_pyload)[1] = nalu;
			((BYTE*)rtpframe.m_pyload)[1] = 0x40 | ((BYTE*)rtpframe.m_pyload)[1];//结束标志
			memcpy(2 + (BYTE*)rtpframe.m_pyload, pFrame + RTP_MAX_SIZE * count + 1, restsize);
			SendFrame(rtpframe, client);
			rtpframe.m_head.serial++;
		}
	}
	else {//小帧直接封包发送
		rtpframe.m_pyload.resize(frame.size() - sepsize);
		memcpy(rtpframe.m_pyload, pFrame, frame.size() - sepsize);
		SendFrame(rtpframe, client);
		rtpframe.m_head.serial++;
	}
	//RTP时间戳按90000Hz时钟、24fps递增
	rtpframe.m_head.timestamp += 90000 / 24;
	//按30fps速率限速，控制发送节奏
	Sleep(1000 / 30);
	return 0;
}

// 检测H.264 Annex B起始码长度：0x00000001返回4，0x000001返回3
int RTPHelper::GetFrameSepSize(EBuffer& frame)
{
	BYTE buf[] = { 0,0,0,1 };
	if (memcmp(frame, buf, 4) == 0)return 4;
	return 3;
}

// 通过UDP发送一个完整的RTP帧（Header + Payload）到客户端地址
int RTPHelper::SendFrame(const EBuffer& frame, const EAddress& client)
{
	int ret = sendto(m_udp, frame, frame.size(), 0, client, client.size());
	return 0;
}

// RTPHeader默认构造：版本=2，payload type=96(H264)，ssrc固定值，其余清零
RTPHeader::RTPHeader()
{
	csrccount = 0;
	extension = 0;
	padding = 0;
	version = 2;
	pytype = 96;
	mark = 0;
	serial = 0;
	timestamp = 0;
	ssrc = 0x98765432;
	memset(csrc, 0, sizeof(csrc));
}

// RTPHeader拷贝构造：按实际头部长度（12 + 4*csrccount字节）内存拷贝
RTPHeader::RTPHeader(const RTPHeader& header)
{
	memset(csrc, 0, sizeof(csrc));
	int size = 14 + 4 * csrccount;
	memcpy(this, &header, size);
}

// RTPHeader赋值运算符
RTPHeader& RTPHeader::operator=(const RTPHeader& header)
{
	if (this != &header) {
		int size = 14 + 4 * csrccount;
		memcpy(this, &header, size);
	}
	return *this;
}

// 将RTPHeader转换为网络字节序的二进制缓冲区，用于拼接RTP数据包
RTPHeader::operator EBuffer()
{
	RTPHeader header = *this;
	header.serial = htons(header.serial);
	header.timestamp = htonl(header.timestamp);
	header.ssrc = htonl(header.ssrc);
	int size = 12 + 4 * csrccount;
	EBuffer result(size);
	memcpy(result, &header, size);
	return result;
}

// 将RTPFrame（Header + Payload）拼接为可直接发送的完整字节流
RTPFrame::operator EBuffer()
{
	EBuffer result;
	result += (EBuffer)m_head;
	result += m_pyload;
	return result;
}
