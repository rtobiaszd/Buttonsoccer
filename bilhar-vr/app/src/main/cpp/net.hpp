// Multiplayer local (mesma rede Wi-Fi), sem servidor externo:
// um Quest hospeda (host, fisica autoritativa) e o outro entra (guest).
// Descoberta por broadcast UDP; estado/intencoes em pacotes de texto UDP.
#pragma once
#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#include <cstring>
#include <string>

namespace bvnet {

constexpr int kPort = 47778;

struct Udp {
  int fd = -1;
  sockaddr_in peer{};
  bool hasPeer = false;

  bool open() {
    close();
    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return false;
    int yes = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
    setsockopt(fd, SOL_SOCKET, SO_BROADCAST, &yes, sizeof(yes));
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(kPort);
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(fd, (sockaddr*)&addr, sizeof(addr)) < 0) { close(); return false; }
    int flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    hasPeer = false;
    return true;
  }
  void close() {
    if (fd >= 0) ::close(fd);
    fd = -1;
    hasPeer = false;
  }
  bool isOpen() const { return fd >= 0; }

  void sendTo(const sockaddr_in& dst, const std::string& msg) {
    if (fd < 0) return;
    sendto(fd, msg.data(), msg.size(), 0, (const sockaddr*)&dst, sizeof(dst));
  }
  void sendPeer(const std::string& msg) { if (hasPeer) sendTo(peer, msg); }
  void broadcast(const std::string& msg) {
    sockaddr_in dst{};
    dst.sin_family = AF_INET;
    dst.sin_port = htons(kPort);
    dst.sin_addr.s_addr = htonl(INADDR_BROADCAST);
    sendTo(dst, msg);
  }
  // Retorna true se recebeu pacote; preenche msg e from.
  bool poll(std::string& msg, sockaddr_in& from) {
    if (fd < 0) return false;
    char buf[4096];
    socklen_t len = sizeof(from);
    ssize_t n = recvfrom(fd, buf, sizeof(buf) - 1, 0, (sockaddr*)&from, &len);
    if (n <= 0) return false;
    buf[n] = 0;
    msg.assign(buf, (size_t)n);
    return true;
  }
};

inline bool sameAddr(const sockaddr_in& a, const sockaddr_in& b) {
  return a.sin_addr.s_addr == b.sin_addr.s_addr && a.sin_port == b.sin_port;
}

}  // namespace bvnet
