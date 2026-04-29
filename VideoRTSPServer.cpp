// VideoRTSPServer.cpp : 此文件包含 "main" 函数。程序执行将在此处开始并结束。
//

#include "RTSPServer.h"

#include <iostream>

// 程序入口：创建RTSP服务器，绑定554端口后启动，按任意键退出
int main()
{
	RTSPServer server;
	server.Init();
	server.Invoke();
	printf("press any key to stop...\r\n");
	getchar();
	server.Stop();
	return 0;
}
