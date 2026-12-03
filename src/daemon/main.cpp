#include "ServerConfig.hpp"
#include "handlers.hpp"
#include "server.hpp"
#include "signal.hpp"
#include "utils.hpp"
#include <Logger.hpp>
#include <csignal>
#include <fcntl.h>
#include <cstring>
#include <poll.h>
#include <string>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#include <vector>

int main(int argc, char *argv[]) {
    if (argc < 2) {
        std::cerr << "Error: argument expected" << std::endl;
    }
    Configs configs;

    configs.setConfigPath(argv[1]);

    int result = ini_parse(argv[1], handler, &configs);
    if (result < 0) {
        std::cerr << "Could not open config file\n";
        return 1;
    } else if (result > 0) {
        std::cerr << "Parse error on line " << result << "\n";
        return 1;
    }
    if (Logger::get().open(configs.server.getLogFile()) < 0 ||
        Logger::get().writePid(configs.server.getPidFile()) < 0) {
        return errno;
    }

    openlog("taskmaster-prod", LOG_PID | LOG_CONS, LOG_DAEMON);
    Logger::get().info("Taskmasterd started with pid " + std::to_string(getpid()));

    int server_fd = ServerConfig::startDaemonServer();
    if (server_fd == -1)
        return EXIT_FAILURE;

    if (dropPrivilegesServer(configs.server.getUser()) == -1)
        return EXIT_FAILURE;

    setup_signal_handlers();

    // accept() is drained in a loop, so it must not block
    fcntl(server_fd, F_SETFD, FD_CLOEXEC);
    fcntl(server_fd, F_SETFL, fcntl(server_fd, F_GETFL) | O_NONBLOCK);

    std::vector<pollfd> fds;
    fds.push_back({server_fd, POLLIN, 0});

    configs.startAllConfigs();
    std::cout << "--- Daemon Started ---" << std::endl;

    while (true) {
        std::vector<pollfd> pfds = fds;
        for (size_t i = 1; i < pfds.size(); ++i)
            if (hasPendingOutput(pfds[i].fd))
                pfds[i].events |= POLLOUT;
        std::vector<AttachedClients> attachedClients;
        configs.addAttachedFds(pfds, attachedClients);

        int ready = poll(pfds.data(), pfds.size(), 1000);
        if (ready < 0) {
            if (errno != EINTR) {
                perror("poll");
                break;
            }
            ready = 0;
        }

        if (ready > 0) {
            readAttachedClients(fds, pfds, attachedClients);
        }

        if (stop_requested)
            break;

        if (reload_requested) {
            reload_requested = 0;
            handleReload(-1, configs);
        }

        if (child_exited) {
            child_exited = 0;
            handleDeadProcesses(configs);
        }

        time_t now = time(nullptr);
        for (auto &[name, cfg] : configs.m_configs)
            for (auto &p : cfg.programs)
                cfg.tick(p, now);

        for (auto &[name, cfg] : configs.m_configs)
            cfg.reapExiled();

        configs.reapExiledConfigs();

        if (ready == 0)
            continue;

        if (fds[0].revents & POLLIN) {
            int client_fd;
            while ((client_fd = accept(server_fd, nullptr, nullptr)) >= 0) {
                // O_NONBLOCK: a slow client must never stall the daemon.
                // FD_CLOEXEC: supervised programs must not inherit client sockets.
                fcntl(client_fd, F_SETFD, FD_CLOEXEC);
                fcntl(client_fd, F_SETFL, fcntl(client_fd, F_GETFL) | O_NONBLOCK);
                fds.push_back({client_fd, POLLIN, 0});
            }
        }
        if (!readClientInputs(fds, configs))
            return 1;
    }

    cleanup(fds, configs);
    return 0;
}
