#ifndef VPSMC_LIB_H
#define VPSMC_LIB_H

#include <string>
#include <vector>
#include <mutex>
#include <map>

// --- Configuration Structure ---
struct Config {
    std::string servers_json_path;
    std::string log_directory_path;
    std::string exchange_rates_path;
    std::string default_base_currency;
    int ssh_timeout;
    std::string config_file_location;
};


// --- New Nested Data Structures for the v2 Schema ---

struct PublicKey {
    std::string type;
    std::string md5;
    std::string sha256;
};

struct NetworkInfo {
    std::string ipv4;
    std::string ipv6;
};

struct Specs {
    int cpu_cores = 0;
    double memory_gb = 0.0;
    double swap_gb = 0.0;
    double disk_used_percent = -1.0;
    double disk2_used_percent = -1.0;
    double disk3_used_percent = -1.0;
    std::string disk1_device, disk1_mount;
    std::string disk2_device, disk2_mount;
    std::string disk3_device, disk3_mount;
};

struct OSInfo {
    std::string name;
    std::string version;
};

struct Flags {
    bool c4 = false;
    bool o2 = false;
    bool s3 = false;
};

struct UpdateInfo {
    int count = 0;
    std::string status;
};

struct Metrics {
    double uptime_days = 0.0;
    std::vector<std::string> blockchains;
};

struct RebootChecklist {
    int user_count = -1;
    int open_files_count = -1;
    bool data_saved = false;
    bool history_saved = false;
    bool log_uploaded = false;
    int user_reboot_locks = -1;
    std::vector<std::string> logged_in_users_cache;
    std::vector<std::string> open_files_cache;
    std::vector<std::string> user_locks_cache;
    bool is_all_clear = false;
};


// --- Core Server Data Structure (v2) ---
struct Server {
    int id = 0;
    std::string nick;
    std::string canonical_name;
    std::vector<PublicKey> public_keys;
    NetworkInfo network;
    std::string provider;
    std::string hpa; // Hosting Provider Abbreviation
    int monthly_cost_cents = 0;
    std::string cost_currency = "USD";
    std::string purpose;
    std::string jump_host; // New field for jump host support
    Specs specs;
    OSInfo os;
    Flags flags;
    bool reboot_required = false;
    UpdateInfo updates;
    std::string status = "unknown";
    std::vector<std::string> tags;
    std::string last_checked;
    Metrics metrics;
    RebootChecklist reboot_checks;

    // --- Live Data (not saved to JSON) ---
    std::string ssh_user;
    bool is_checking = false;
    double uptime_seconds = -1.0;
    double idle_seconds = -1.0;
    double cpu_load_percent = -1.0;
};

// --- Function Declarations ---

// File and Configuration Utilities
bool load_config(Config& config);
std::string expand_path(const std::string& path);
std::vector<Server> loadServers(const std::string& path);
void save_servers(const std::string& path, const std::vector<Server>& servers);
std::map<std::string, double> load_exchange_rates(const std::string& path, const Config& config);

// Remote Server Interaction (Worker Functions)
void fetch_ssh_user(Server* server, std::mutex* mtx);
void fetch_uptime(Server* server, std::mutex* mtx);
void fetch_cpu_cores(Server* server, std::mutex* mtx);
void fetch_os_info(Server* server, std::mutex* mtx);
void fetch_canonical_name(Server* server, std::mutex* mtx);
void fetch_swap_info(Server* server, std::mutex* mtx);
void fetch_disk_info(Server* server, std::mutex* mtx);
void check_server_status(Server* server, std::mutex* mtx, const Config& config);
void fetch_logged_in_users(Server& server, const Config& config, bool force_refresh = false);
void fetch_user_count(Server* server, std::mutex* mtx);
void fetch_open_files(Server& server, const Config& config, bool force_refresh = false);
void fetch_user_reboot_locks(Server& server, const Config& config, bool force_refresh = false);
void fetch_data_saved_flag(Server* server, std::mutex* mtx);
void fetch_history_saved_flag(Server* server, std::mutex* mtx);
void fetch_log_uploaded_flag(Server* server, std::mutex* mtx);

// Command Generation
std::string get_status_check_command(const Server& server, bool verbose = false);

// Logging Utilities
void log_message(const std::string& log_dir, const std::string& server_nick, const std::string& message);
std::string get_timestamp();

#endif // VPSMC_LIB_H

