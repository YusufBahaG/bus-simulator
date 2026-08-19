#ifndef UDP_BUS_H
#define UDP_BUS_H

#include <string>
#include <thread>
#include <functional>
#include <atomic>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <sys/socket.h>
#include <arpa/inet.h>
#include <unistd.h>
#endif

class UdpBus {
public:
    UdpBus(const std::string& ip, int port); //
    
    ~UdpBus();

    void sendData(const std::string& data);

    void setReceiveCallback(std::function<void(const std::string&)> callback);

    void startListening();

    void stop();

private:
    std::string ip_address;
    int bus_port;
    
#ifdef _WIN32
    SOCKET sock;
#else
    int sock;
#endif

    struct sockaddr_in broadcast_addr;
    
    std::thread listener_thread;
    
    std::atomic<bool> is_running;
    bool socket_closed;

    std::function<void(const std::string&)> on_receive;

    void receiveLoop();
    
    void initSocket();
};

#endif