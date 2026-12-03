#include "handlers.hpp"
#include "utils.hpp"

int handler(void *user, const char *section, const char *name, const char *value) {
    auto *cfg = static_cast<Configs *>(user);
    std::string sect(section), setting(name), val(value);
    int err = 1;
    if (sect.rfind("program:", 0) == 0) {
        std::string progname = sect.substr(8);
        ProgramConfig &pc = cfg->m_configs[progname];
        pc.setName(progname);
        err = pc.parseSetting(setting, val);
    } else if (sect == "supervisord") {
        err = cfg->server.parseSetting(setting, val);
    }
    return err;
}

void handleDeadProcesses(Configs &configs) {
    int status;
    pid_t pid;

    while ((pid = waitpid(-1, &status, WNOHANG)) > 0) {
        auto [cfg, p] = configs.findByPid(pid);
        if (!p)
            continue;
        cfg->onExit(*p, status);

        std::vector<int> waiters;
        waiters.swap(p->waiting_clients);
        if (waiters.empty())
            continue;

        const char *msg = p->state == State::Starting ? "restarted\n" : "stopped\n";
        for (int fd : waiters) {
            // this is if we ever go back to group delete.
            bool othersPending = false;
            for (auto &q : cfg->programs)
                if (std::find(q.waiting_clients.begin(), q.waiting_clients.end(), fd) != q.waiting_clients.end())
                    othersPending = true;
            if (!othersPending)
                reply(fd, msg);
        }
        if (cfg->isExiled()) {
            std::string name = cfg->getName();
            configs.m_configs.erase(name);
        }
    }
}

void readAttachedClients(std::vector<pollfd> &fds, std::vector<pollfd> &pfds,
                         std::vector<AttachedClients> &attachedClients) {
    for (size_t i = 0; i < fds.size(); ++i)
        fds[i].revents = pfds[i].revents;
    for (size_t k = 0; k < attachedClients.size(); ++k)
        if (pfds[fds.size() + k].revents & (POLLIN | POLLHUP | POLLERR)) {
            AttachedClients &w = attachedClients[k];
            if (w.isErr)
                w.cfg->onErrReadable(*w.p);
            else
                w.cfg->onMasterReadable(*w.p);
        }
}

void handleAttachedInput(program &p, const char *buf, ssize_t n) {
    const char *key = static_cast<const char *>(memchr(buf, DETACH_KEY, n));
    ssize_t len = key ? key - buf : n;
    if (len > 0)
        write(p.master_fd, buf, len);
    if (key) {
        sendRaw(p.attached_client, std::string(1, DETACH_KEY));
        p.attached_client = -1;
    }
}

static constexpr size_t MAX_LINE = 64 * 1024;

static void dropClient(std::vector<pollfd> &fds, size_t i, Configs &configs) {
    int fd = fds[i].fd;
    configs.forgetClient(fd);
    dropPendingOutput(fd);
    close(fd);
    fds.erase(fds.begin() + i);
}

// Consumes every complete line buffered for this client. While the client is
// attached to a program, its bytes are raw terminal input instead of commands.
static int processClientInput(int client_fd, ClientState &cs, Configs &configs) {
    while (!cs.inbuf.empty()) {
        if (program *ap = configs.findAttached(client_fd)) {
            handleAttachedInput(*ap, cs.inbuf.data(), cs.inbuf.size());
            cs.inbuf.clear();
            return 1;
        }
        size_t nl = cs.inbuf.find('\n');
        if (nl == std::string::npos)
            return cs.inbuf.size() > MAX_LINE ? CLIENT_DISCONNECT : 1;

        std::string line = cs.inbuf.substr(0, nl);
        cs.inbuf.erase(0, nl + 1);
        if (!line.empty() && line.back() == '\r')
            line.pop_back();

        int err = handleCommands(client_fd, line, configs);
        if (err == SHUTDOWN || err == CLIENT_DISCONNECT)
            return err;
    }
    return 1;
}

int readClientInputs(std::vector<pollfd> &fds, Configs &configs) {
    for (size_t i = fds.size(); i-- > 1;) {
        int client_fd = fds[i].fd;
        short revents = fds[i].revents;

        if (revents & POLLOUT)
            flushPendingOutput(client_fd);
        if (!(revents & (POLLIN | POLLHUP | POLLERR)))
            continue;

        char buf[4096];
        ssize_t n = read(client_fd, buf, sizeof(buf));
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR))
            continue;
        if (n <= 0) {
            dropClient(fds, i, configs);
            continue;
        }

        ClientState &cs = configs.clients[client_fd];
        cs.inbuf.append(buf, n);
        int err = processClientInput(client_fd, cs, configs);
        if (err == SHUTDOWN) {
            cleanup(fds, configs);
            return 0;
        } else if (err == CLIENT_DISCONNECT) {
            dropClient(fds, i, configs);
        }
    }
    return 1;
}
