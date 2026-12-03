#include "client.hpp"
#include <csignal>
#include <readline/readline.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#include <utils.hpp>

#define SOCK_PATH "/tmp/supervisor.sock"

static int handler(void *user, const char *section, const char *name, const char *value) {
    auto *cfg = static_cast<ClientConfig *>(user);
    std::string sect(section), setting(name), val(value);
    int err = 1;
    if (sect == "supervisorctl") {
        err = cfg->parseSetting(setting, val);
    }
    return err;
}

int main(int argc, char *argv[]) {
    if (argc < 2) {
        std::cerr << "Error: argument expected" << std::endl;
    }

    ClientConfig config;
    int result = ini_parse(argv[1], handler, &config);
    if (result < 0) {
        std::cerr << "Could not open config file\n";
        return 1;
    } else if (result > 0) {
        std::cerr << "Parse error on line " << result << "\n";
        return 1;
    }

    signal(SIGPIPE, SIG_IGN);
    int fd = ClientConfig::startClient();
    if (fd == -1)
        return EXIT_FAILURE;

    char *line;
    rl_attempted_completion_function = command_completion;
    while ((line = readline("supervisor> ")) != nullptr) {
        std::string input(line);
        if (!input.empty()) {
            add_history(line);
        }
        free(line);

        if (input == "help") {
            std::cout << HELP_STRING << std::endl;
        } else if (!input.empty()) {
            if (!printUnsolicited(fd) || !sendLine(fd, input)) {
                std::cerr << "Connection to the server lost\n";
                break;
            }
            if (input.rfind("attach", 0) == 0) {
                attachSession(fd);
                continue;
            }
            if (!readResponseAndPrint(fd)) {
                std::cerr << "Connection to the server lost\n";
                break;
            }
        }
    }
    clear_history();
    close(fd);
    return 0;
}
