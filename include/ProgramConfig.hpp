#ifndef PROGRAM_CONFIG_HPP
#define PROGRAM_CONFIG_HPP

#include "Logger.hpp"
#include <algorithm>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <filesystem>
#include <iostream>
#include <map>
#include <regex>
#include <set>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

#define SCROLLBACK_MAX 16384

namespace fs = std::filesystem;

enum class State { Stopped, Starting, Running, Backoff, Stopping, Exited, Fatal };

struct program {
    std::string name;
    pid_t pid = -1;
    int exitcode = -1;
    int exitsig = -1;
    State state = State::Starting;
    time_t start_time = 0;
    int curr_retries = 0;
    time_t backoff_until = 0;
    bool killing = false; // a stop was requested
    time_t kill_deadline = 0;
    std::vector<int> waiting_clients; // clients waiting for this program to finish stopping
    bool restarting = false;
    bool spawn_failed = false;

    int master_fd = -1;
    int err_fd = -1;
    int attached_client = -1;
    std::string scrollback;
    bool exiled = false;

    void addWaiter(int fd) {
        if (fd != -1 && std::find(waiting_clients.begin(), waiting_clients.end(), fd) == waiting_clients.end())
            waiting_clients.push_back(fd);
    }

    void print() {
        std::cout << std::boolalpha << "program{pid=" << pid << " state=" << static_cast<int>(state)
                  << " start_time=" << start_time << " curr_retries=" << curr_retries
                  << " backoff_until=" << backoff_until << " killing=" << killing << " kill_deadline=" << kill_deadline
                  << " waiting_clients=" << waiting_clients.size() << " restarting=" << restarting << "}\n";
    }
};

class ProgramConfig {
  private:
    std::string name;
    std::string cmd;
    int numprocs = 1;
    bool autostart = true;
    int startsecs = 1;
    enum class AutoRestart { Always, Never, Unexpected } autorestart = AutoRestart::Unexpected;
    std::vector<int> exitcodes = {0};
    int startretries = 3;
    int stopsignal = SIGTERM;
    int stoptime = 10;
    int stopwaitsecs = 10;
    bool discard_stdout = false, discard_stderr = false;
    std::string stdout_logfile = "", stderr_logfile = "";
    std::map<std::string, std::string> envMap;
    std::vector<std::string> env;
    std::vector<char *> envptr;
    std::string workingdir = "";
    mode_t m_umask = 022; // Octal value
    std::string user;

    // runtime
    bool m_exiled_program = false; // mtg reference, marked for complete destruction, not just "stopped"
    int fdout = 0;
    int fderr = 0;

    // Parsing
    std::set<std::string> m_seen;
    template <typename T> bool setOnce(const std::string &setting, T &field, T value) {
        if (!m_seen.insert(setting).second) {
            std::cerr << "Can't set '" << setting << "' twice in [" << name << "]\n";
            return false;
        }
        field = std::move(value);
        return true;
    }

    bool isNameTaken(std::string name);
    
    public:
    std::vector<program> programs;
    
    void printSettings() const;
    int parseSetting(const std::string &setting, const std::string &value);
    bool requestStop(program &p, int client_fd);
    bool shouldAutostart() const { return autostart; }
    void startProgram(program &p);
    int startAllPrograms();
    void softLaunchPrograms();
    void scaleToNumprocs();

    void tick(program &p, time_t now);
    void onExit(program &p, int status);
    int parseSignals(std::string signal);
    void setState(State state, program &p);

    // getter
    std::string getName() const { return name; }
    bool getAutoStart() const { return autostart; }
    int getStartSecs() const;
    char **getEnvp();

    // setter
    void setName(std::string newName) { name = newName; }
    void setProgramName(program &p);
    void setConfigToExile() { m_exiled_program = true; }
    bool isExiled() const { return m_exiled_program; }

    void onMasterReadable(program &p);
    void onErrReadable(program &p);
    void closeMaster(program &p);
    void closeErr(program &p);

    static bool areSettingsEqual(const ProgramConfig &a, const ProgramConfig &b);
    static void copySettings(const ProgramConfig &src, ProgramConfig &dest);

    // environment
    int addEnvironnement(const std::string &value);
    void fillEnvp();

    // redirection
    int openLog(const std::string &path, const std::string &identifier);
    void redirectFiles();
    int openRedirection();
    void removeOlderLogFile(const std::string &identifier);
    int generateRandomFile(const std::string &identifier);
    void ensureRedirection();
    void closeRedirection();

    void reapExiled();
};

int dropPrivilegesProgram(const std::string &user);

#endif