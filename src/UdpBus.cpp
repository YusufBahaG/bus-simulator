#include "UdpBus.h"
#include <iostream>
#include <cstring>

UdpBus::UdpBus(const std::string& ip, int port) : ip_address(ip), bus_port(port), is_running(false), socket_closed(false) {
    initSocket();
}

UdpBus::~UdpBus() {
    stop();
#ifdef _WIN32
    WSACleanup();
#endif
}

void UdpBus::initSocket() {
#ifdef _WIN32
    WSADATA wsaData;
    if (WSAStartup(MAKEWORD(2, 2), &wsaData) != 0) {
        std::cerr << "[HATA] WSAStartup basarisiz oldu." << std::endl;
        exit(EXIT_FAILURE);
    }
#endif
    sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
#ifdef _WIN32
    if (sock == INVALID_SOCKET) {
#else
    if (sock < 0) {
#endif
        std::cerr << "[HATA] Soket olusturulamadi." << std::endl;
        exit(EXIT_FAILURE);
    }

    int broadcastEnable = 1;
#ifdef _WIN32
    setsockopt(sock, SOL_SOCKET, SO_BROADCAST, (const char*)&broadcastEnable, sizeof(broadcastEnable));
#else
    setsockopt(sock, SOL_SOCKET, SO_BROADCAST, &broadcastEnable, sizeof(broadcastEnable));
#endif
    int reuseEnable = 1;
#ifdef _WIN32
    setsockopt(sock, SOL_SOCKET, SO_REUSEADDR, (const char*)&reuseEnable, sizeof(reuseEnable));
#else
    setsockopt(sock, SOL_SOCKET, SO_REUSEADDR, &reuseEnable, sizeof(reuseEnable));
#endif
    struct sockaddr_in recv_addr;
    memset(&recv_addr, 0, sizeof(recv_addr));
    recv_addr.sin_family = AF_INET;
    recv_addr.sin_port = htons(bus_port);
    if (inet_pton(AF_INET, ip_address.c_str(), &recv_addr.sin_addr) != 1) {
        std::cerr << "[HATA] Gecersiz bus_ip degeri: " << ip_address << std::endl;
        exit(EXIT_FAILURE);
    }

    if (bind(sock, (struct sockaddr*)&recv_addr, sizeof(recv_addr)) < 0) {
        std::cerr << "[HATA] Bind basarisiz. Port baska bir program tarafindan kullaniliyor olabilir." << std::endl;
        exit(EXIT_FAILURE);
    }

    memset(&broadcast_addr, 0, sizeof(broadcast_addr));
    broadcast_addr.sin_family = AF_INET;
    broadcast_addr.sin_port = htons(bus_port);
    inet_pton(AF_INET, "255.255.255.255", &broadcast_addr.sin_addr);
}

void UdpBus::setReceiveCallback(std::function<void(const std::string&)> callback) {
    on_receive = callback;
}

void UdpBus::startListening() {
    if (!is_running) {
        is_running = true;
        listener_thread = std::thread(&UdpBus::receiveLoop, this);
    }
}


void UdpBus::stop() {
    // Soket kapatma, is_running'den BAGIMSIZ olarak tek seferlik calisir.
    // Eskiden bu fonksiyon "if (!is_running) return;" ile basliyordu; bu da
    // startListening() hic cagrilmamis (dinlemeye hic baslamamis, orn.
    // sadece gonderen bir UdpBus) bir nesnenin soketini stop()/destructor
    // hicbir zaman kapatmamasina yol aciyordu.
    if (socket_closed) return;
    socket_closed = true;

    is_running = false;

#ifdef _WIN32
    closesocket(sock);
#else
    close(sock);
#endif

    if (listener_thread.joinable()) {
        listener_thread.join();
    }
}

void UdpBus::receiveLoop() {
    char buffer[1024];
    struct sockaddr_in sender_addr;
#ifdef _WIN32
    int sender_len = sizeof(sender_addr);
#else
    socklen_t sender_len = sizeof(sender_addr);
#endif

    while (is_running) {
        memset(buffer, 0, 1024);
        int bytes_received = recvfrom(sock, buffer, 1024, 0, (struct sockaddr*)&sender_addr, &sender_len);
        
        if (bytes_received > 0) {
            std::string received_data(buffer, bytes_received);
            if (on_receive) {
                on_receive(received_data);
            }
        }
    }
}
void UdpBus::sendData(const std::string& data) {
    sendto(sock, data.c_str(), data.length(), 0, (struct sockaddr*)&broadcast_addr, sizeof(broadcast_addr));
}