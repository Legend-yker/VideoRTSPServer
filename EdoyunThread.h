#pragma once
#include <atomic>
#include <vector>
#include <mutex>
#include <Windows.h>
#include <varargs.h>

// 调试日志工具：将格式化字符串输出到VS调试输出窗口
class ETool {
public:
	// 封装vsprintf + OutputDebugStringA，支持printf风格格式化
	static void ETrace(const char* format, ...) {
		va_list ap;
		va_start(ap, format);
		std::string sBuffer;
		sBuffer.resize(1024 * 10);
		vsprintf((char*)(sBuffer.c_str()), format, ap);
		OutputDebugStringA(sBuffer.c_str());
		va_end(ap);
	}
};

#ifndef TRACE
#define TRACE ETool::ETrace
#endif

// 所有需要作为线程工作体的类的基类，提供成员函数指针调用支持
class ThreadFuncBase {};
typedef int (ThreadFuncBase::* FUNCTYPE)();

// 将对象指针和成员函数指针打包为可调用单元，实现类型安全的线程任务分发
class ThreadWorker {
public:
	ThreadWorker() :thiz(NULL), func(NULL) {};

	// 用对象和成员函数指针构造，obj需为ThreadFuncBase子类
	ThreadWorker(void* obj, FUNCTYPE f) :thiz((ThreadFuncBase*)obj), func(f) {}

	ThreadWorker(const ThreadWorker& worker) {
		thiz = worker.thiz;
		func = worker.func;
	}
	ThreadWorker& operator=(const ThreadWorker& worker) {
		if (this != &worker) {
			thiz = worker.thiz;
			func = worker.func;
		}
		return *this;
	}

	// 调用绑定的成员函数，若未绑定返回-1
	int operator()() {
		if (IsValid()) {
			return (thiz->*func)();
		}
		return -1;
	}
	// 判断是否已绑定有效的对象和函数
	bool IsValid() const {
		return (thiz != NULL) && (func != NULL);
	}
private:
	ThreadFuncBase* thiz;
	FUNCTYPE func;
};


// 单线程封装：内部持有一个工作循环线程，可随时切换绑定的ThreadWorker任务
class EdoyunThread
{
public:
	EdoyunThread() {
		m_hThread = NULL;
		m_bStatus = false;
	}

	~EdoyunThread() {
		Stop();
	}

	// 启动内部工作线程，返回true表示成功
	bool Start() {
		m_bStatus = true;
		m_hThread = (HANDLE)_beginthread(&EdoyunThread::ThreadEntry, 0, this);
		if (!IsValid()) {
			m_bStatus = false;
		}
		return m_bStatus;
	}

	// 检查线程是否仍在运行（WaitForSingleObject超时表示线程活跃）
	bool IsValid() {
		if (m_hThread == NULL || (m_hThread == INVALID_HANDLE_VALUE))return false;
		return WaitForSingleObject(m_hThread, 0) == WAIT_TIMEOUT;
	}

	// 停止线程：设标志位后等待1秒，超时则强制TerminateThread
	bool Stop() {
		if (m_bStatus == false)return true;
		m_bStatus = false;
		DWORD ret = WaitForSingleObject(m_hThread, 1000);
		if (ret == WAIT_TIMEOUT) {
			TerminateThread(m_hThread, -1);
		}
		UpdateWorker();
		return ret == WAIT_OBJECT_0;
	}

	// 替换当前绑定的工作任务；传空worker则清除任务（线程进入空转等待）
	void UpdateWorker(const ::ThreadWorker& worker = ::ThreadWorker()) {
		if (m_worker.load() != NULL && (m_worker.load() != &worker)) {
			::ThreadWorker* pWorker = m_worker.load();
			TRACE("delete pWorker = %08X m_worker = %08X\r\n", pWorker, m_worker.load());
			m_worker.store(NULL);
			delete pWorker;
		}
		if (m_worker.load() == &worker)return;
		if (!worker.IsValid()) {
			m_worker.store(NULL);
			return;
		}
		::ThreadWorker* pWorker = new ::ThreadWorker(worker);
		TRACE("new pWorker = %08X m_worker = %08X\r\n", pWorker, m_worker.load());
		m_worker.store(pWorker);
	}

	// 判断当前线程是否处于空闲状态（无绑定任务）
	bool IsIdle() {
		if (m_worker.load() == NULL)return true;
		return !m_worker.load()->IsValid();
	}
private:
	// 线程内部循环：有任务则调用，返回负值时自动清除任务；无任务则Sleep(1)等待
	void ThreadWorker() {
		while (m_bStatus) {
			if (m_worker.load() == NULL) {
				Sleep(1);
				continue;
			}
			::ThreadWorker worker = *m_worker.load();
			if (worker.IsValid()) {
				if (WaitForSingleObject(m_hThread, 0) == WAIT_TIMEOUT) {
					int ret = worker();
					if (ret != 0) {
						TRACE("thread found warning code %d\r\n", ret);
					}
					if (ret < 0) {
						::ThreadWorker* pWorker = m_worker.load();
						m_worker.store(NULL);
						delete pWorker;
					}
				}
			}
			else {
				Sleep(1);
			}
		}
	}
	// _beginthread入口：转发到实例方法ThreadWorker()
	static void ThreadEntry(void* arg) {
		EdoyunThread* thiz = (EdoyunThread*)arg;
		if (thiz) {
			thiz->ThreadWorker();
		}
		_endthread();
	}
private:
	HANDLE m_hThread;                    // Win32线程句柄
	bool m_bStatus;                      // false=线程将退出，true=线程运行中
	std::atomic<::ThreadWorker*> m_worker; // 原子指针保证任务切换的线程安全
};

// 固定大小线程池：持有N个EdoyunThread，通过DispatchWorker将任务派发给空闲线程
class EdoyunThreadPool
{
public:
	// 预分配size个线程对象（尚未启动）
	EdoyunThreadPool(size_t size) {
		m_threads.resize(size);
		for (size_t i = 0; i < size; i++)
			m_threads[i] = new EdoyunThread();
	}
	EdoyunThreadPool() {}
	~EdoyunThreadPool() {
		Stop();
		for (size_t i = 0; i < m_threads.size(); i++) {
			delete m_threads[i];
			m_threads[i] = NULL;
		}
		m_threads.clear();
	}
	// 启动所有线程；若任一失败则全部停止并返回false
	bool Invoke() {
		bool ret = true;
		for (size_t i = 0; i < m_threads.size(); i++) {
			if (m_threads[i]->Start() == false) {
				ret = false;
				break;
			}
		}
		if (ret == false) {
			for (size_t i = 0; i < m_threads.size(); i++) {
				m_threads[i]->Stop();
			}
		}
		return ret;
	}
	// 停止所有线程
	void Stop() {
		for (size_t i = 0; i < m_threads.size(); i++) {
			m_threads[i]->Stop();
		}
	}

	// 找到第一个空闲线程并绑定worker；所有线程忙时返回-1，成功返回线程索引
	int DispatchWorker(const ThreadWorker& worker) {
		int index = -1;
		m_lock.lock();
		for (size_t i = 0; i < m_threads.size(); i++) {
			if (m_threads[i]->IsIdle()) {
				m_threads[i]->UpdateWorker(worker);
				index = i;
				break;
			}
		}
		m_lock.unlock();
		return index;
	}

	// 检查指定索引的线程是否仍在运行
	bool CheckThreadValid(size_t index) {
		if (index < m_threads.size()) {
			return m_threads[index]->IsValid();
		}
		return false;
	}
private:
	std::mutex m_lock;                    // 保护DispatchWorker的线程安全
	std::vector<EdoyunThread*> m_threads; // 线程对象列表
};
