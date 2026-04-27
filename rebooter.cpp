/*
    rebooter - A utility to check and manage server reboot/update status.

    This program reads server information from 'servers.json', checks each one
    for pending updates or a required reboot, and presents an interactive,
    filterable report using ncurses. It uses the vpsmc_lib shared library.

    Version: v0.49

    Compilation Instruction (using the Makefile):
    make rebooter
*/
#include <iostream>
#include <vector>
#include <string>
#include <thread>
#include <mutex>
#include <ncursesw/ncurses.h>
#include <locale.h>
#include <cstring>
#include <atomic>
#include <cstdlib> // For setenv
#include <algorithm> // For std::find_if
#include <tuple>
#include "vpsmc_lib.h" // The shared library header

// --- Enums and Globals ---
enum class ViewMode { ALL, UPDATE_ONLY, REBOOT_ONLY };
enum class DetailView { WHL, OFL, DSAV, HST, RL, BLK };
enum class SortKey { ID, NICKNAME, OS, UPDATES, REBOOT, WHL, OFL, DSAV, HST, RL, BLK, GO };
ViewMode current_view = ViewMode::ALL;
DetailView current_detail_view = DetailView::WHL;
SortKey current_sort_key = SortKey::ID;
bool sort_ascending = true;
std::mutex server_mutex;
std::atomic<bool> data_changed = true;
std::atomic<int> running_threads;
Config config; // Global config object

// --- Forward Declarations ---
void redraw_dynamic_content(std::vector<Server>& display_list, size_t total_servers, size_t start_row, size_t selected_row);
void draw_static_header(int max_x);
void draw_server_list(const std::vector<Server>& display_list, size_t start_row, size_t selected_row, int max_y, int max_x);
void draw_details_pane(const Server& server, int max_y, int max_x);
void draw_footer(int max_y, int max_x, bool is_loading);
void sort_servers(std::vector<Server>& servers, SortKey key, bool ascending);
void show_sort_popup(SortKey& key, bool& ascending);
void update_sort_indicator();
void launch_all_checks_for_server(Server& server);

// --- ncurses Drawing ---
void draw_static_header(int max_x) {
    attron(A_BOLD | COLOR_PAIR(1));
    for(int y = 0; y < 3; ++y) {
        move(y,0);
        for(int i = 0; i < max_x; ++i) addch(' ');
    }
    
    mvprintw(1, 1, "%-3s %-10s %-12s %-7s %-6s %-4s %-4s %-4s %-4s %-4s %-3s %-3s", "ID", "NICKNAME", "OS", "UPDATES", "REBOOT", "WHL", "OFL", "DSAV", "HST", "RL", "BLK", "GO");
    mvprintw(2, 1, "%-3s %-10s %-12s %-7s %-6s %-4s %-4s %-4s %-4s %-4s %-3s %-3s", "---", "----------", "------------", "-------", "------", "----", "----", "----", "----", "----", "---", "---");
    
    attroff(A_BOLD | COLOR_PAIR(1));
}

void update_sort_indicator() {
    draw_static_header(getmaxx(stdscr));
    
    attron(A_BOLD | COLOR_PAIR(1));
    const char* arrow = sort_ascending ? " ▲" : " ▼";
    int x_pos = 0;

    switch(current_sort_key) {
        case SortKey::ID: x_pos = 3; break;
        case SortKey::NICKNAME: x_pos = 14; break;
        case SortKey::OS: x_pos = 26; break;
        case SortKey::UPDATES: x_pos = 34; break;
        case SortKey::REBOOT: x_pos = 41; break;
        case SortKey::WHL: x_pos = 46; break;
        case SortKey::OFL: x_pos = 51; break;
        case SortKey::DSAV: x_pos = 56; break;
        case SortKey::HST: x_pos = 61; break;
        case SortKey::RL: x_pos = 66; break;
        case SortKey::BLK: x_pos = 70; break;
        case SortKey::GO: x_pos = 74; break;
    }
    
    mvprintw(0, x_pos, "%s", arrow);
    attroff(A_BOLD | COLOR_PAIR(1));
}


void draw_server_list(const std::vector<Server>& display_list, size_t start_row, size_t selected_row, int max_y, int max_x) {
    const int LIST_START_Y = 3;
    const int PANE_START_Y = max_y / 2;
    const int list_height = PANE_START_Y - LIST_START_Y;

    for (int i = 0; i < list_height; ++i) {
        int y = LIST_START_Y + i;
        size_t server_idx = start_row + i;
        
        bool is_even_row = (i % 2 != 0);
        int base_color = is_even_row ? 6 : 5;
        
        int green_pair = is_even_row ? 17 : 16;
        int blue_pair = is_even_row ? 19 : 18;
        int red_pair = is_even_row ? 21 : 20;
        int update_pair = is_even_row ? 23 : 22;
        int reboot_pair = is_even_row ? 25 : 24;

        if(server_idx < display_list.size()) {
            const auto& s = display_list[server_idx];
            
            int current_row_color = (server_idx == selected_row) ? 3 : base_color;
            attron(COLOR_PAIR(current_row_color));

            for(int x = 0; x < max_x; ++x) mvaddch(y, x, ' ');

            std::string os_str = s.os.name.substr(0,2) + " " + s.os.version;
            
            mvprintw(y, 1, "%-3d %-10s %-12.12s", s.id, s.nick.c_str(), os_str.c_str());
            
            if (s.is_checking) {
                mvprintw(y, 28, "  ...  ");
            } 
            
            if (s.updates.count > 0) {
                attron(COLOR_PAIR(update_pair));
                mvprintw(y, 28, "  %-5d", s.updates.count);
                attron(COLOR_PAIR(current_row_color));
            }

            if (s.reboot_required) {
                attron(COLOR_PAIR(reboot_pair));
                mvprintw(y, 36, "RBT");
                attron(COLOR_PAIR(current_row_color));
            }
            
            bool is_go = s.reboot_required;
            
            // WHL
            if (s.reboot_checks.user_count >= 0) {
                attron(s.reboot_checks.user_count == 0 ? green_pair : blue_pair);
                mvprintw(y, 43, "%d", s.reboot_checks.user_count);
                if(s.reboot_checks.user_count > 0) is_go = false;
            }
            attron(COLOR_PAIR(current_row_color));

            // OFL
            if (s.reboot_checks.open_files_count >= 0) {
                attron(s.reboot_checks.open_files_count == 0 ? green_pair : blue_pair);
                mvprintw(y, 48, "%d", s.reboot_checks.open_files_count);
                if(s.reboot_checks.open_files_count > 0) is_go = false;
            }
            attron(COLOR_PAIR(current_row_color));

            // DSAV
            if (s.reboot_checks.data_saved) {
                attron(green_pair);
                mvprintw(y, 53, "Y");
            }
            attron(COLOR_PAIR(current_row_color));
            if(!s.reboot_checks.data_saved) is_go = false;
            
            // HST
            if (s.reboot_checks.history_saved) {
                attron(green_pair);
                mvprintw(y, 58, "Y");
            }
            attron(COLOR_PAIR(current_row_color));
            if(!s.reboot_checks.history_saved) is_go = false;

            // RL
            if (s.reboot_checks.log_uploaded) {
                attron(green_pair);
                mvprintw(y, 63, "Y");
            }
            attron(COLOR_PAIR(current_row_color));
            if(!s.reboot_checks.log_uploaded) is_go = false;

            // BLK
            if (s.reboot_checks.user_reboot_locks >= 0) {
                attron(s.reboot_checks.user_reboot_locks == 0 ? green_pair : blue_pair);
                mvprintw(y, 68, "%d", s.reboot_checks.user_reboot_locks);
                if(s.reboot_checks.user_reboot_locks > 0) is_go = false;
            }
            attron(COLOR_PAIR(current_row_color));
            
            if (s.reboot_checks.is_all_clear) {
                attron(COLOR_PAIR(green_pair));
                mvaddwstr(y, 72, L"🟢");
            } else if (is_go) {
                attron(COLOR_PAIR(green_pair));
                mvprintw(y, 72, "GO");
            } else {
                attron(COLOR_PAIR(red_pair));
                mvaddwstr(y, 72, L"🔴");
            }
        }
        attroff(COLOR_PAIR(base_color));
    }
}


void draw_details_pane(const Server& server, int max_y, int max_x) {
    const int PANE_START_Y = max_y / 2;
    attron(A_BOLD | COLOR_PAIR(1));
    for (int i = 0; i < max_x; ++i) mvaddch(PANE_START_Y, i, '-');
    attroff(A_BOLD | COLOR_PAIR(1));

    for(int y = PANE_START_Y + 1; y < max_y - 1; ++y) {
        for(int x = 0; x < max_x; ++x) mvaddch(y, x, ' ');
    }
    
    const char* title = "";
    const std::vector<std::string>* content = nullptr;

    switch(current_detail_view) {
        case DetailView::WHL: title = "--- Who is Logged In ---"; content = &server.reboot_checks.logged_in_users_cache; break;
        case DetailView::OFL: title = "--- Open .swp Files ---"; content = &server.reboot_checks.open_files_cache; break;
        case DetailView::DSAV: title = "--- Data Saved Status ---"; break;
        case DetailView::HST: title = "--- History Saved Status ---"; break;
        case DetailView::RL: title = "--- Log Uploaded Status ---"; break;
        case DetailView::BLK: title = "--- User Reboot Locks ---"; content = &server.reboot_checks.user_locks_cache; break;
    }
    
    mvprintw(PANE_START_Y + 2, 2, "%s (%s)", server.nick.c_str(), title);
    
    if (content) {
        int current_line = PANE_START_Y + 4;
        for(const auto& line : *content) {
            if(current_line >= max_y -1) break;
            mvprintw(current_line++, 2, "  %s", line.c_str());
        }
    }
}


void draw_footer(int max_y, int max_x, bool is_loading) {
    attron(COLOR_PAIR(1));
    move(max_y - 1, 0);
    for(int i = 0; i < max_x; ++i) addch(' ');
    
    const char* help_text = "[A]ll|[U]pdate|[O]nly Reboot|s:Sort|r/R: Check|[Q]uit";
    const char* version_text = "rebooter v0.49";
    
    std::string status_symbol = is_loading ? "↻" : "✅";
    char footer_right_str[100];
    snprintf(footer_right_str, sizeof(footer_right_str), "%s %s", version_text, status_symbol.c_str());

    mvprintw(max_y - 1, 1, "%s", help_text);
    mvprintw(max_y - 1, max_x - strlen(footer_right_str) - 2, "%s", footer_right_str);
    
    attroff(A_BOLD | COLOR_PAIR(1));
    refresh();
}

void redraw_dynamic_content(std::vector<Server>& servers, size_t total_servers, size_t start_row, size_t selected_row) {
    clear();
    int max_y, max_x;
    getmaxyx(stdscr, max_y, max_x);

    draw_static_header(max_x);
    update_sort_indicator();
    
    char title_buf[100];
    snprintf(title_buf, sizeof(title_buf), "VPS Reboot & Update Status Checker (Showing %ld of %ld)", servers.size(), total_servers);
    int title_x = (max_x - strlen(title_buf)) / 2;
    attron(A_BOLD | COLOR_PAIR(1));
    mvprintw(0, title_x, "%s", title_buf);
    attroff(A_BOLD | COLOR_PAIR(1));
    
    draw_server_list(servers, start_row, selected_row, max_y, max_x);
    if (!servers.empty() && selected_row < servers.size()) {
        draw_details_pane(servers[selected_row], max_y, max_x);
    }
    
    refresh();
}

// --- Main Program Logic ---
int main(int argc, char* argv[]) {
    setenv("TERM", "xterm-256color", 1);
    setlocale(LC_ALL, "en_US.UTF-8");

    if (!load_config(config)) {
        return 1;
    }

    if (argc > 1 && (strcmp(argv[1], "-v") == 0 || strcmp(argv[1], "--version") == 0)) {
        std::cout << "rebooter v0.49" << std::endl;
        return 0;
    }

    auto all_servers = loadServers(config.servers_json_path);
    if (all_servers.empty()) {
        std::cerr << "Error: No servers found in " << config.servers_json_path << std::endl;
        return 1;
    }

    initscr();            
    cbreak();             
    noecho();             
    keypad(stdscr, TRUE); 
    curs_set(0);          

    if (has_colors()) {
        start_color();
        if (COLORS >= 256) {
            init_pair(1, 255, 24); init_pair(2, 255, 196); init_pair(3, 16, 226);
            init_pair(4, 255, 16); init_pair(5, 0, 81); init_pair(6, 0, 51);
            init_pair(7, 16, 208); 
            init_pair(12, 46, -1); // Green
            init_pair(14, COLOR_BLUE, -1); 
            init_pair(15, COLOR_RED, -1);
            init_pair(16, 46, 81); // Green on light
            init_pair(17, 46, 51); // Green on dark
            init_pair(18, COLOR_BLUE, 81); // Blue on light
            init_pair(19, COLOR_BLUE, 51); // Blue on dark
            init_pair(20, COLOR_RED, 81); // Red on light
            init_pair(21, COLOR_RED, 51); // Red on dark
            init_pair(22, 16, 81); // Yellow on light
            init_pair(23, 16, 51); // Yellow on dark
            init_pair(24, 255, 196); // White on Red
            init_pair(25, 255, 196); 
            init_pair(26, 253, 238); // Pop-up stripe light
            init_pair(27, 253, 240); // Pop-up stripe dark
            init_pair(28, COLOR_WHITE, 238); // White text on light gray
            init_pair(29, COLOR_WHITE, 240); // White text on dark gray
            init_pair(30, 44, 24); // Turquoise on blue
        } else {
            init_pair(1, COLOR_WHITE, COLOR_BLUE); init_pair(2, COLOR_WHITE, COLOR_RED);
            init_pair(3, COLOR_BLACK, COLOR_YELLOW); init_pair(4, COLOR_BLUE, -1);
            init_pair(5, COLOR_WHITE, COLOR_BLACK); init_pair(6, COLOR_WHITE, COLOR_BLACK);
            init_pair(7, COLOR_BLACK, COLOR_CYAN); init_pair(12, COLOR_GREEN, -1);
            init_pair(14, COLOR_BLUE, -1); init_pair(15, COLOR_RED, -1);
        }
    }
    
    int max_y, max_x;
    getmaxyx(stdscr, max_y, max_x);
    draw_static_header(max_x);
    draw_server_list({}, 0, 0, max_y, max_x); // Draw empty list
    draw_footer(max_y, max_x, true); // Show loading status

    std::mutex servers_mutex;
    running_threads = 0;
    for (auto& server : all_servers) {
        launch_all_checks_for_server(server);
    }

    size_t selected_row = 0;
    size_t start_row = 0;
    std::vector<Server> filtered_list;
    timeout(200);

    while (true) {
        if (data_changed) {
            std::lock_guard<std::mutex> lock(servers_mutex);
            filtered_list.clear();
            for(const auto& s : all_servers) {
                if (current_view == ViewMode::ALL) {
                    filtered_list.push_back(s);
                } else if (current_view == ViewMode::UPDATE_ONLY && s.updates.status == "pending") {
                    filtered_list.push_back(s);
                } else if (current_view == ViewMode::REBOOT_ONLY && s.reboot_required) {
                    filtered_list.push_back(s);
                }
            }
            if (selected_row >= filtered_list.size()) {
                selected_row = filtered_list.empty() ? 0 : filtered_list.size() - 1;
            }
            sort_servers(filtered_list, current_sort_key, sort_ascending);
            redraw_dynamic_content(filtered_list, all_servers.size(), start_row, selected_row);
            draw_footer(max_y, max_x, (running_threads > 0));
            data_changed = false;
        }
        
        int ch = getch(); 
        if (ch != ERR) {
            data_changed = true;
            int list_height = (max_y / 2) - 3;
            switch (ch) {
                case KEY_UP:
                case 'k':
                    if (selected_row > 0) {
                        selected_row--;
                        if(selected_row < start_row) {
                            start_row = selected_row;
                        }
                    }
                    break;
                case KEY_DOWN:
                case 'j':
                    if (!filtered_list.empty() && selected_row < filtered_list.size() - 1) {
                        selected_row++;
                         if (list_height > 0 && selected_row >= start_row + list_height) {
                           start_row = selected_row - list_height + 1;
                        }
                    }
                    break;
                case KEY_LEFT:
                    current_detail_view = static_cast<DetailView>((static_cast<int>(current_detail_view) - 1 + 6) % 6);
                    break;
                case KEY_RIGHT:
                    current_detail_view = static_cast<DetailView>((static_cast<int>(current_detail_view) + 1) % 6);
                    break;
                case 'a': case 'A':
                    current_view = ViewMode::ALL;
                    selected_row = 0;
                    start_row = 0;
                    break;
                case 1: // Ctrl-A
                    {
                        std::lock_guard<std::mutex> lock(servers_mutex);
                        for(auto& server : all_servers) {
                            server.reboot_checks.is_all_clear = (server.updates.count == 0 &&
                                                                server.reboot_checks.user_count == 0 &&
                                                                server.reboot_checks.open_files_count == 0 &&
                                                                server.reboot_checks.user_reboot_locks == 0);
                        }
                    }
                    break;
                case 'u': case 'U':
                    current_view = ViewMode::UPDATE_ONLY;
                    selected_row = 0;
                    start_row = 0;
                    break;
                case 'o': case 'O':
                    current_view = ViewMode::REBOOT_ONLY;
                    selected_row = 0;
                    start_row = 0;
                    break;
                case 's': case 'S':
                    show_sort_popup(current_sort_key, sort_ascending);
                    break;
                case 'r':
                    if (!filtered_list.empty() && selected_row < filtered_list.size()) {
                        int server_id = filtered_list[selected_row].id;
                        auto it = std::find_if(all_servers.begin(), all_servers.end(), 
                                               [server_id](const Server& s){ return s.id == server_id; });
                        if (it != all_servers.end()) {
                            launch_all_checks_for_server(*it);
                        }
                        touchwin(stdscr);
                    }
                    break;
                case 'R':
                    {
                        std::lock_guard<std::mutex> lock(servers_mutex);
                        for (auto& server : all_servers) {
                           launch_all_checks_for_server(server);
                        }
                    }
                    break;
                case 'q': case 'Q':
                    endwin();
                    return 0;
                case KEY_RESIZE:
                    clear();
                    getmaxyx(stdscr, max_y, max_x);
                    draw_static_header(max_x);
                    draw_footer(max_y,max_x, (running_threads > 0));
                    break;
            }
        }
    }
    
    endwin();
    return 0;
}


void launch_all_checks_for_server(Server& server) {
    if (server.is_checking) return;
    server.is_checking = true;

    running_threads++;
    std::thread([&server](){ check_server_status(&server, &server_mutex, config); running_threads--; data_changed = true; }).detach();
    running_threads++;
    std::thread([&](){ fetch_logged_in_users(server, config, true); running_threads--; data_changed = true; }).detach();
    running_threads++;
    std::thread([&](){ fetch_user_count(&server, &server_mutex); running_threads--; data_changed = true; }).detach();
    running_threads++;
    std::thread([&](){ fetch_open_files(server, config, true); running_threads--; data_changed = true; }).detach();
    running_threads++;
    std::thread([&](){ fetch_user_reboot_locks(server, config, true); running_threads--; data_changed = true; }).detach();
    running_threads++;
    std::thread([&](){ fetch_data_saved_flag(&server, &server_mutex); running_threads--; data_changed = true; }).detach();
    running_threads++;
    std::thread([&](){ fetch_history_saved_flag(&server, &server_mutex); running_threads--; data_changed = true; }).detach();
    running_threads++;
    std::thread([&](){ fetch_log_uploaded_flag(&server, &server_mutex); running_threads--; data_changed = true; }).detach();
}


void sort_servers(std::vector<Server>& servers, SortKey key, bool ascending) {
    std::stable_sort(servers.begin(), servers.end(), [&](const Server& a, const Server& b) {
        bool result = false;
        
        auto ci_less = [](const std::string& s1, const std::string& s2) {
            std::string s1_lower = s1;
            std::string s2_lower = s2;
            std::transform(s1_lower.begin(), s1_lower.end(), s1_lower.begin(),
                           [](unsigned char c){ return std::tolower(c); });
            std::transform(s2_lower.begin(), s2_lower.end(), s2_lower.begin(),
                           [](unsigned char c){ return std::tolower(c); });
            return s1_lower < s2_lower;
        };

        switch(key) {
            case SortKey::ID:       result = a.id < b.id; break;
            case SortKey::NICKNAME: result = ci_less(a.nick, b.nick); break;
            case SortKey::OS:       result = (a.os.name + a.os.version) < (b.os.name + b.os.version); break;
            case SortKey::UPDATES:
                if ((a.updates.count > 0) != (b.updates.count > 0)) result = (a.updates.count > 0) < (b.updates.count > 0);
                else if (a.updates.count != b.updates.count) result = a.updates.count < b.updates.count;
                else result = a.id < b.id;
                break;
            case SortKey::REBOOT:
                if (a.reboot_required != b.reboot_required) result = a.reboot_required < b.reboot_required;
                else result = a.id < b.id;
                break;
            case SortKey::WHL:
                if ((a.reboot_checks.user_count > 0) != (b.reboot_checks.user_count > 0)) result = (a.reboot_checks.user_count > 0) < (b.reboot_checks.user_count > 0);
                else if (a.reboot_checks.user_count != b.reboot_checks.user_count) result = a.reboot_checks.user_count < b.reboot_checks.user_count;
                else result = a.id < b.id;
                break;
            case SortKey::OFL:
                if ((a.reboot_checks.open_files_count > 0) != (b.reboot_checks.open_files_count > 0)) result = (a.reboot_checks.open_files_count > 0) < (b.reboot_checks.open_files_count > 0);
                else if (a.reboot_checks.open_files_count != b.reboot_checks.open_files_count) result = a.reboot_checks.open_files_count < b.reboot_checks.open_files_count;
                else result = a.id < b.id;
                break;
            case SortKey::BLK:
                if ((a.reboot_checks.user_reboot_locks > 0) != (b.reboot_checks.user_reboot_locks > 0)) result = (a.reboot_checks.user_reboot_locks > 0) < (b.reboot_checks.user_reboot_locks > 0);
                else if (a.reboot_checks.user_reboot_locks != b.reboot_checks.user_reboot_locks) result = a.reboot_checks.user_reboot_locks < b.reboot_checks.user_reboot_locks;
                else result = a.id < b.id;
                break;
            case SortKey::DSAV:
                if (a.reboot_checks.data_saved != b.reboot_checks.data_saved) result = a.reboot_checks.data_saved < b.reboot_checks.data_saved;
                else result = a.id < b.id;
                break;
            case SortKey::HST:
                if (a.reboot_checks.history_saved != b.reboot_checks.history_saved) result = a.reboot_checks.history_saved < b.reboot_checks.history_saved;
                else result = a.id < b.id;
                break;
            case SortKey::RL:
                if (a.reboot_checks.log_uploaded != b.reboot_checks.log_uploaded) result = a.reboot_checks.log_uploaded < b.reboot_checks.log_uploaded;
                else result = a.id < b.id;
                break;
            case SortKey::GO: {
                bool a_go = a.reboot_required && a.reboot_checks.user_count == 0 && a.reboot_checks.open_files_count == 0 && a.reboot_checks.data_saved && a.reboot_checks.history_saved && a.reboot_checks.log_uploaded && a.reboot_checks.user_reboot_locks == 0;
                bool b_go = b.reboot_required && b.reboot_checks.user_count == 0 && b.reboot_checks.open_files_count == 0 && b.reboot_checks.data_saved && b.reboot_checks.history_saved && b.reboot_checks.log_uploaded && b.reboot_checks.user_reboot_locks == 0;
                if (a_go != b_go) { result = a_go < b_go; } else { result = a.id < b.id; }
                break;
            }
        }
        return ascending ? result : !result;
    });
}

void show_sort_popup(SortKey& key, bool& ascending) {
    int max_y, max_x;
    getmaxyx(stdscr, max_y, max_x);
    int height = 12, width = 56;
    int start_y = (max_y - height) / 2;
    int start_x = (max_x - width) / 2;

    WINDOW* win = newwin(height, width, start_y, start_x);
    wbkgd(win, COLOR_PAIR(1));
    
    attron(COLOR_PAIR(30));
    box(win, 0, 0);
    attroff(COLOR_PAIR(30));

    wattron(win, A_BOLD | COLOR_PAIR(1));
    mvwprintw(win, 1, (width - 17) / 2, "Select Sort Key");
    wattroff(win, A_BOLD | COLOR_PAIR(1));
    
    const std::vector<std::tuple<const char*, char, SortKey>> sort_options = {
        {"ID", 'I', SortKey::ID}, {"Nickname", 'N', SortKey::NICKNAME},
        {"OS", 'O', SortKey::OS}, {"Updates", 'U', SortKey::UPDATES},
        {"Reboot", 'B', SortKey::REBOOT}, {"Who Logged In", 'W', SortKey::WHL},
        {"Open Files", 'F', SortKey::OFL}, {"Data Saved", 'D', SortKey::DSAV},
        {"History Saved", 'H', SortKey::HST}, {"Remote Log", 'R', SortKey::RL},
        {"Boot Lock", 'L', SortKey::BLK}, {"Go Status", 'G', SortKey::GO}
    };

    for(size_t i=0; i < 6; ++i) { // Loop for 6 rows
        bool is_even_row = (i % 2 != 0);
        int stripe_pair = is_even_row ? 27 : 26;
        int text_pair = 28;
        
        wattron(win, COLOR_PAIR(stripe_pair));
        int row = 3 + i;
        mvwprintw(win, row, 1, "%*s", width - 2, ""); 

        if (i < sort_options.size()) {
            char buf[50];
            snprintf(buf, sizeof(buf), "%2ld. %s (%c)", i+1, std::get<0>(sort_options[i]), std::get<1>(sort_options[i]));
            wattron(win, COLOR_PAIR(text_pair));
            mvwprintw(win, row, 2, "%-25s", buf);
            wattroff(win, COLOR_PAIR(text_pair));
        }
        
        if (i + 6 < sort_options.size()) {
            char buf[50];
            snprintf(buf, sizeof(buf), "%2ld. %s (%c)", i+7, std::get<0>(sort_options[i+6]), std::get<1>(sort_options[i+6]));
            wattron(win, COLOR_PAIR(text_pair));
            mvwprintw(win, row, 28, "%-25s", buf);
            wattroff(win, COLOR_PAIR(text_pair));
        }
        wattroff(win, COLOR_PAIR(stripe_pair));
    }
    
    wattron(win, A_BOLD | COLOR_PAIR(1));
    mvwprintw(win, height - 2, 2, "Press letter or number & ENTER, or q to close.");
    wattroff(win, A_BOLD | COLOR_PAIR(1));

    wrefresh(win);

    int ch;
    std::string num_buffer;
    while(true) {
        ch = wgetch(win);
        if (isdigit(ch)) {
            if (num_buffer.length() < 2) {
                num_buffer += ch;
                wattron(win, A_BOLD | COLOR_PAIR(1));
                mvwprintw(win, height - 2, 48, "[%-2s]", num_buffer.c_str());
                wattroff(win, A_BOLD | COLOR_PAIR(1));
                wrefresh(win);
            }
            continue;
        }

        SortKey new_key = key;
        bool key_found = false;

        if (ch == '\n' || ch == KEY_ENTER) {
            if (!num_buffer.empty()) {
                int num = std::stoi(num_buffer);
                if (num >= 1 && (size_t)num <= sort_options.size()) {
                    new_key = std::get<2>(sort_options[num - 1]);
                    key_found = true;
                }
            }
        } else if (isalpha(ch)) {
            ch = toupper(ch);
            for(const auto& opt : sort_options) {
                if(std::get<1>(opt) == ch) {
                    new_key = std::get<2>(opt);
                    key_found = true;
                    break;
                }
            }
        } else if (ch == 'q' || ch == 's') {
             delwin(win); return;
        }

        if (key_found) {
            if (new_key == key) {
                ascending = !ascending;
            } else {
                key = new_key;
                switch (new_key) {
                    case SortKey::UPDATES:
                    case SortKey::REBOOT:
                    case SortKey::WHL:
                    case SortKey::OFL:
                    case SortKey::BLK:
                        ascending = false; // Default to descending
                        break;
                    default:
                        ascending = true; // Default to ascending
                        break;
                }
            }
        }
        delwin(win);
        return;
    }
}

