#include "MideaFile.h"

// 默认构造：文件指针和类型均置为无效状态
MideaFile::MideaFile()
	:m_file(NULL), m_type(-1)
{}

// 析构时自动关闭文件
MideaFile::~MideaFile()
{
	Close();
}

// 以二进制只读方式打开媒体文件，记录文件大小并重置读取位置
int MideaFile::Open(const EBuffer& path, int nType)
{
	m_file = fopen(path, "rb");
	if (m_file == NULL) {
		return -1;
	}
	m_type = nType;
	fseek(m_file, 0, SEEK_END);
	m_size = ftell(m_file);
	Reset();
	return 0;
}

// 根据媒体类型读取一帧：当前仅支持type=96(H.264)
EBuffer MideaFile::ReadOneFrame()
{
	switch (m_type) {
	case 96:
		return ReadH264Frame();
	}
	return EBuffer();
}

// 关闭文件句柄并重置类型标记
void MideaFile::Close()
{
	m_type = -1;
	if (m_file != NULL) {
		FILE* file = m_file;
		m_file = NULL;
		fclose(file);
	}
}

// 将文件读取指针重置到起始位置，用于循环播放
void MideaFile::Reset()
{
	if (m_file) {
		fseek(m_file, 0, SEEK_SET);
	}
}

// 从当前位置向后扫描，查找H.264 Annex B起始码（0x000001或0x00000001），返回其文件偏移和长度
long MideaFile::FindH264Head(int& headsize)
{
	while (!feof(m_file)) {
		char c = 0x7F;
		while (!feof(m_file)) {
			c = fgetc(m_file);
			if (c == 0)break;
		}
		if (!feof(m_file)) {
			c = fgetc(m_file);
			if (c == 0) {
				c = fgetc(m_file);
				if (c == 1) {//找到3字节起始码 0x000001
					headsize = 3;
					return ftell(m_file) - 3;
				}
				else if (c == 0) {
					c = fgetc(m_file);
					if (c == 1) {//找到4字节起始码 0x00000001
						headsize = 4;
						return ftell(m_file) - 4;
					}
				}
			}
		}
	}
	return -1;
}

// 定位相邻两个起始码之间的数据作为一个完整NALU帧并读出
EBuffer MideaFile::ReadH264Frame()
{
	if (m_file) {
		int headsize = 0;
		long off = FindH264Head(headsize);
		if (off == -1)return EBuffer();
		fseek(m_file, off + headsize, SEEK_SET);
		long tail = FindH264Head(headsize);
		if (tail == -1) tail = m_size;//最后一帧直接读到文件末尾
		long size = tail - off;
		fseek(m_file, off, SEEK_SET);
		EBuffer result(size);
		fread(result, 1, size, m_file);
		return result;
	}
	return EBuffer();
}
