#include "client.hpp"
#include "utils.hpp"
#include <cerrno>
#include <poll.h>
#include <sys/socket.h>
#include <termios.h>
#include <unistd.h>

// Bytes received but not consumed yet. Responses are '\0'-terminated frames; after
// an "ATTACHED" frame, what remains here is the start of the raw stream.
static std::string g_rbuf;

bool sendLine(int fd, const std::string &line) {
    std::string msg = line + "\n";
    size_t off = 0;
    while (off < msg.size()) {
        ssize_t n = send(fd, msg.data() + off, msg.size() - off, MSG_NOSIGNAL);
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
            return false;
        off += n;
    }
    return true;
}

static bool readFrame(int fd, std::string &out) {
    while (true) {
        size_t pos = g_rbuf.find('\0');
        if (pos != std::string::npos) {
            out = g_rbuf.substr(0, pos);
            g_rbuf.erase(0, pos + 1);
            return true;
        }
        char buf[4096];
        ssize_t n = read(fd, buf, sizeof buf);
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
            return false;
        g_rbuf.append(buf, n);
    }
}

bool readResponseAndPrint(int fd) {
    std::string resp;
    if (!readFrame(fd, resp))
        return false;
    std::cout << resp << std::flush;
    return true;
}

// Nothing is expected between a response and the next command, so anything
// already waiting on the socket (e.g. "Server is shutting down") is unsolicited.
bool printUnsolicited(int fd) {
    pollfd p = {fd, POLLIN, 0};
    while (poll(&p, 1, 0) > 0 && (p.revents & (POLLIN | POLLHUP | POLLERR))) {
        char buf[4096];
        ssize_t n = read(fd, buf, sizeof buf);
        if (n <= 0)
            return false;
        g_rbuf.append(buf, n);
    }
    size_t pos;
    while ((pos = g_rbuf.find('\0')) != std::string::npos) {
        std::cout << g_rbuf.substr(0, pos) << std::flush;
        g_rbuf.erase(0, pos + 1);
    }
    return true;
}

void attachSession(int fd) {
    char buf[4096];
    ssize_t n;
    std::string resp;
    if (!readFrame(fd, resp))
        return;
    if (resp != "ATTACHED\n") {
        std::cout << resp; // an ERROR
        return;
    }

    termios orig, raw;
    tcgetattr(STDIN_FILENO, &orig);
    raw = orig;
    cfmakeraw(&raw);
    raw.c_oflag |= OPOST | ONLCR; //\r\n then becomes \r\r\n
    tcsetattr(STDIN_FILENO, TCSANOW, &raw);
    write(STDOUT_FILENO, "[attached, Ctrl-] to detach]\r\n", 30);

    bool done = false;
    auto show = [&](const char *p, size_t len) {
        const char *key = static_cast<const char *>(memchr(p, DETACH_KEY, len));
        write(STDOUT_FILENO, p, key ? key - p : len);
        if (key)
            done = true;
    };
    std::string scrollback;
    scrollback.swap(g_rbuf);
    show(scrollback.data(), scrollback.size());

    pollfd pfds[2] = {{STDIN_FILENO, POLLIN, 0}, {fd, POLLIN, 0}};
    while (!done) {
        if (poll(pfds, 2, -1) < 0) {
            if (errno == EINTR)
                continue;
            break;
        }
        if (pfds[0].revents & POLLIN) {
            n = read(STDIN_FILENO, buf, sizeof buf);
            if (n <= 0)
                break;
            write(fd, buf, n); 
        }
        if (pfds[1].revents & (POLLIN | POLLHUP)) {
            n = read(fd, buf, sizeof buf);
            if (n <= 0)
                break;
            show(buf, n);
        }
    }
    tcsetattr(STDIN_FILENO, TCSANOW, &orig); 
    std::cout << "\n[detached]\n";
}