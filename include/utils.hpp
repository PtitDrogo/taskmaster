#ifndef UTILS_HPP
#define UTILS_HPP

#include <cstddef>
#include <string>
#include <unistd.h>

// Protocol: every command is one '\n'-terminated line (client -> daemon), and every
// response is terminated by a '\0' byte (daemon -> client). While a client is
// attached to a program, both directions are raw bytes until DETACH_KEY.

// Sends msg as one framed response (msg + '\0'). Never blocks: what the socket
// cannot take right away is queued and flushed when the fd becomes writable.
void reply(int fd, const std::string &msg);
// Same, for raw (unframed) bytes: attached program output, DETACH_KEY.
void sendRaw(int fd, const char *data, size_t len);
inline void sendRaw(int fd, const std::string &s) { sendRaw(fd, s.data(), s.size()); }

bool hasPendingOutput(int fd);
// Returns true once the queue for fd is empty.
bool flushPendingOutput(int fd);
// Forget the queue of an fd that is about to be closed.
void dropPendingOutput(int fd);

bool notifyDiscord(const std::string &message);

constexpr char DETACH_KEY = 0x1d; // Ctrl-]

#endif