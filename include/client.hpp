#ifndef CLIENT_HPP
#define CLIENT_HPP

#include <readline/history.h>
#include <readline/readline.h>
#include <sstream>
#include <string>

#include "ClientConfig.hpp"
#include "ini.h"

#define HELP_STRING "status - start - stop - restart\nreload - attach - shutdown"

bool sendLine(int fd, const std::string &line);
bool readResponseAndPrint(int fd); // false: connection lost
bool printUnsolicited(int fd);     // false: connection lost
char **command_completion(const char *text, int start, int end);
void attachSession(int fd);

#endif