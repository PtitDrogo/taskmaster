#include "utils.hpp"
#include <cerrno>
#include <sys/socket.h>
#include <unordered_map>

namespace {
// Bytes a client could not take yet, per fd. A client that falls this far behind
// is cut off instead of letting the daemon grow without bound.
std::unordered_map<int, std::string> g_outq;
constexpr size_t OUTQ_MAX = 1 << 20;
} // namespace

void sendRaw(int fd, const char *data, size_t len) {
    if (fd < 0 || len == 0)
        return;

    auto it = g_outq.find(fd);
    if (it == g_outq.end()) {
        ssize_t n = send(fd, data, len, MSG_NOSIGNAL | MSG_DONTWAIT);
        if (n == static_cast<ssize_t>(len))
            return;
        if (n < 0) {
            if (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR)
                return; // peer is gone: poll() reports the hangup, the daemon drops the client
            n = 0;
        }
        data += n;
        len -= n;
        it = g_outq.emplace(fd, std::string()).first;
    }
    it->second.append(data, len);
    if (it->second.size() > OUTQ_MAX) {
        shutdown(fd, SHUT_RDWR); // poll() reports the hangup and the daemon drops the client
        g_outq.erase(it);
    }
}

void reply(int fd, const std::string &msg) {
    if (fd == -1)
        return;
    std::string framed = msg;
    framed.push_back('\0');
    sendRaw(fd, framed);
}

bool hasPendingOutput(int fd) { return g_outq.find(fd) != g_outq.end(); }

bool flushPendingOutput(int fd) {
    auto it = g_outq.find(fd);
    if (it == g_outq.end())
        return true;
    while (!it->second.empty()) {
        ssize_t n = send(fd, it->second.data(), it->second.size(), MSG_NOSIGNAL | MSG_DONTWAIT);
        if (n > 0) {
            it->second.erase(0, n);
        } else if (n < 0 && errno == EINTR) {
            continue;
        } else if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
            return false;
        } else {
            g_outq.erase(it); // peer is gone
            return false;
        }
    }
    g_outq.erase(it);
    return true;
}

void dropPendingOutput(int fd) { g_outq.erase(fd); }
