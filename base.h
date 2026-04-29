#pragma once
#include <string>
#include <cstring>
#include <cstdlib>
#include <cstdio>

typedef unsigned char  BYTE;
typedef unsigned int   UINT;
typedef unsigned int   DWORD;

// 二进制/文本通用缓冲区：继承std::string，扩展流式拼接、隐式转换和零填充等操作
class EBuffer :public std::string
{
public:
	// 从C字符串构造，按strlen长度拷贝（不依赖'\0'终止符）
	EBuffer(const char* str) {
		resize(strlen(str));
		memcpy((void*)c_str(), str, size());
	}
	// 构造指定大小的缓冲区，size>0时清零初始化
	EBuffer(size_t size = 0) :std::string() {
		if (size > 0) {
			resize(size);
			memset((void*)c_str(), 0, this->size());
		}
	}
	// 从任意内存区域拷贝构造
	EBuffer(void* buffer, size_t size) :std::string() {
		resize(size);
		memcpy((void*)c_str(), buffer, size);
	}
	~EBuffer() {}
	// 隐式转换为各类指针，方便直接传入C API
	operator char* () const { return (char*)c_str(); }
	operator const char* () const { return c_str(); }
	operator BYTE* () const { return (BYTE*)c_str(); }
	operator void* () const { return (void*)c_str(); }
	// 用新的内存块替换缓冲区内容
	void Update(void* buffer, size_t size) {
		resize(size);
		memcpy((void*)c_str(), buffer, size);
	}
	// 将缓冲区内容全部填充为0（不改变size）
	void Zero() {
		if (size() > 0) memset((void*)c_str(), 0, size());
	}
	// 流式追加另一个EBuffer（自赋值安全）
	EBuffer& operator<<(const EBuffer& str) {
		if (this != &str) {
			*this += str;
		} else {
			EBuffer tmp = str;
			*this += tmp;
		}
		return *this;
	}
	// 流式追加std::string
	EBuffer& operator<<(const std::string& str) {
		*this += str;
		return *this;
	}
	// 流式追加C字符串
	EBuffer& operator<<(const char* str) {
		*this += EBuffer(str);
		return *this;
	}
	// 流式追加整数（转为十进制字符串）
	EBuffer& operator<<(int data) {
		char s[16] = "";
		snprintf(s, sizeof(s), "%d", data);
		*this += s;
		return *this;
	}
	// 从缓冲区内容解析int（atoi）
	const EBuffer& operator>>(int& data) const {
		data = atoi(c_str());
		return *this;
	}
	// 从缓冲区内容解析short（atoi截断）
	const EBuffer& operator>>(short& data) const {
		data = (short)atoi(c_str());
		return *this;
	}
};
