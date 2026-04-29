#pragma once
#include "base.h"

// H.264媒体文件读取器：解析Annex B格式裸流，按NALU边界逐帧提供数据
class MideaFile
{
public:
	MideaFile();
	~MideaFile();
	// 打开媒体文件，nType=96表示H.264，记录文件大小并归位到起始
	int Open(const EBuffer& path, int nType = 96);
	// 读取下一个完整帧；返回size为0时表示文件已读完
	EBuffer ReadOneFrame();
	// 关闭文件句柄
	void Close();
	// 重置读取位置到文件头，用于循环播放
	void Reset();
private:
	// 从当前位置扫描H.264起始码（0x000001或0x00000001），返回其偏移和长度；未找到返回-1
	long FindH264Head(int& headsize);
	// 读取相邻两个起始码之间的完整NALU数据作为一帧
	EBuffer ReadH264Frame();
private:
	long m_size;        // 文件总字节数
	FILE* m_file;       // 文件指针
	EBuffer m_filepath; // 文件路径
	int m_type;         // 媒体类型（96=H264）
};
