#include <httplib.h>
#include <nlohmann/json.hpp>
#include <sqlite3.h>

#include <filesystem>
#include <future>
#include <fstream>
#include <spawn.h>

#include <sys/wait.h>
#include <sys/prctl.h>
#include <sys/stat.h>

#include <fcntl.h>
#include <unistd.h>

#include <iostream>
#include <map>
#include <vector>
#include <mutex>
#include <stdexcept>
#include <cerrno>

using namespace std;

using json = nlohmann::json;

namespace fs = std::filesystem;

using Args = vector<string>;


// ==========================================
// READ DOWNLOAD QUEUE FROM SQLITE
// ==========================================

json queueList() {

    json rows = json::array();

    string dir = "downloads/.queue/";

    string file = dir + "history.db";

    if (!fs::exists(file)) {
        return rows;
    }

    sqlite3* raw = nullptr;

    int rc = sqlite3_open_v2(
        file.c_str(),
        &raw,
        SQLITE_OPEN_READONLY,
        nullptr
    );

    unique_ptr<
        sqlite3,
        decltype(&sqlite3_close)
    > db(raw, sqlite3_close);

    if (rc) {
        throw runtime_error("Queue unavailable");
    }

    sqlite3_busy_timeout(raw, 2000);

    sqlite3_stmt* st = nullptr;

    if (sqlite3_prepare_v2(
        raw,
        "SELECT id,name,state,bytes,"
        "coalesce(level,'medium') "
        "FROM jobs LEFT JOIN priorities "
        "ON job=id "
        "ORDER BY id DESC LIMIT 500",
        -1,
        &st,
        nullptr
    )) {
        throw runtime_error(
            "Queue initializing. Retry shortly."
        );
    }

    unique_ptr<
        sqlite3_stmt,
        decltype(&sqlite3_finalize)
    > stmt(st, sqlite3_finalize);

    while ((rc = sqlite3_step(st)) == SQLITE_ROW) {

        auto text = [&](int i) {
            return string(
                (const char*)sqlite3_column_text(st, i)
            );
        };

        auto id = sqlite3_column_int64(st, 0);

        error_code ec;

        auto bytes = fs::file_size(
            dir + to_string(id) + ".part",
            ec
        );

        rows.push_back({
            {"id", id},
            {"name", text(1)},
            {"state", text(2)},
            {
                "bytes",
                ec ? sqlite3_column_int64(st, 3) : bytes
            },
            {"priority", text(4)}
        });
    }

    if (rc != SQLITE_DONE) {
        throw runtime_error("Queue busy");
    }

    return rows;
}


// ==========================================
// VALIDATE API REQUESTS
// ==========================================


// Local file management: do not traverse hidden paths or symlinks.
bool visiblePart(const string& part) {
    return !part.empty() && part.front() != '.' &&
           !part.ends_with(".part") && !part.ends_with(".tmp") &&
           part.find('\0') == string::npos;
}
bool visiblePath(const fs::path& path) {
    if (path.empty() || path.is_absolute()) return false;
    for (const auto& part : path)
        if (!visiblePart(part.string())) return false;
    return true;
}

json localFiles() {
    json rows = json::array();
    const fs::path root("downloads");
    if (!fs::exists(root)) return rows;
    if (fs::is_symlink(root) || !fs::is_directory(root))
        throw invalid_argument("Unsafe downloads directory");
    error_code ec;
    fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, ec), end;
    if (ec) throw runtime_error("Cannot read downloads directory");
    for (; it != end; it.increment(ec)) {
        if (ec) throw runtime_error("Cannot read all download files");
        auto rel = it->path().lexically_relative(root);
        auto st = it->symlink_status(ec);
        if (ec) throw runtime_error("Cannot inspect download file");
        if (!visiblePath(rel) || fs::is_symlink(st)) {
            it.disable_recursion_pending();
            continue;
        }
        if (!fs::is_regular_file(st)) continue;
        auto bytes = it->file_size(ec);
        if (ec) throw runtime_error("Cannot read download file size");
        rows.push_back({{"path", rel.generic_string()}, {"bytes", bytes}});
        if (rows.size() > 20000) throw runtime_error("Too many files to display");
    }
    if (ec) throw runtime_error("Cannot read all download files");
    return rows;
}

struct LocalFd {
    int fd;
    explicit LocalFd(int value): fd(value) {}
    ~LocalFd() { if (fd >= 0) close(fd); }
    LocalFd(const LocalFd&) = delete;
    LocalFd& operator=(const LocalFd&) = delete;
    void reset(int value) { if (fd >= 0) close(fd); fd = value; }
};
void deleteLocalFile(const string& name) {
    fs::path rel(name);
    if (!visiblePath(rel) || name.find('\0') != string::npos)
        throw invalid_argument("Invalid download file path");
    LocalFd dir(open("downloads", O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC));
    if (dir.fd < 0) throw runtime_error("Downloads directory unavailable");
    for (const auto& component : rel.parent_path()) {
        int next = openat(dir.fd, component.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
        if (next < 0) throw invalid_argument("Unsafe or missing download folder");
        dir.reset(next);
    }
    auto leaf = rel.filename().string();
    struct stat st{};
    if (fstatat(dir.fd, leaf.c_str(), &st, AT_SYMLINK_NOFOLLOW) || !S_ISREG(st.st_mode))
        throw invalid_argument("Only existing regular downloaded files can be deleted");
    if (unlinkat(dir.fd, leaf.c_str(), 0))
        throw runtime_error("Could not delete download file");
}

json localFileJob(const Args& args) {
    try {
        if (args[0] == "files-list")
            return {{"state","done"},{"output",localFiles().dump(-1,' ',false,json::error_handler_t::replace)},{"truncated",false}};
        deleteLocalFile(args.at(1));
        return {{"state","done"},{"output","Deleted " + args.at(1)},{"truncated",false}};
    } catch (const exception& e) {
        return {{"state","failed"},{"output",e.what()},{"truncated",false}};
    }
}

Args command(const json& body) {

    auto get = [&](string key) {

        auto s = body.at(key).get<string>();

        if (
            s.empty() ||
            s.size() > 8192 ||
            s.find('\0') != string::npos
        ) {
            throw invalid_argument(
                "Invalid " + key
            );
        }

        return s;
    };

    string a = get("action");

    if (a == "files-list") return {a};
    if (a == "files-delete") return {a, get("path")};

    // Add download

    if (a == "add") {

        return {
            "queue",
            "add",
            get("url"),
            get("name")
        };
    }

    // Start download queue

    if (a == "run") {

        Args v{"queue", "run"};

        if (body.contains("limit")) {
            v.push_back(get("limit"));
        }

        return v;
    }

    // Control existing downloads

    if (
        a == "pause" ||
        a == "resume" ||
        a == "cancel" ||
        a == "priority"
    ) {

        Args v{
            "queue",
            a,
            get("id")
        };

        if (a == "priority") {
            v.push_back(get("level"));
        }

        return v;
    }

    // HTTP information

    if (a == "probe") {
        return {a, get("url")};
    }

    // ZIP exploration

    if (a == "explore") {

        Args v{
            a,
            get("url")
        };

        if (body.contains("prefix")) {
            v.push_back(get("prefix"));
        }

        return v;
    }

    // ZIP extraction and GitHub operations

    if (a == "extract" || a == "github") {

        string mode = get("mode");

        if (
            mode != "file" &&
            mode != "folder" &&
            !(a == "github" && mode == "list")
        ) {
            throw invalid_argument(
                "Invalid mode"
            );
        }

        if (a == "extract") {

            return {
                a,
                get("url"),
                "--" + mode,
                get("path")
            };
        }

        Args v{
            a,
            mode,
            get("url")
        };

        if (
            mode != "list" ||
            body.contains("path")
        ) {
            v.push_back(get("path"));
        }

        return v;
    }

    // Offline media processing

    if (
        a == "compress" ||
        a == "remove-bg"
    ) {

        string name = get("name");

        fs::path path =
            fs::path("samples") / name;

        if (
            name != path.filename().string() ||
            name.front() == '.' ||
            fs::is_symlink("samples") ||
            fs::is_symlink(path) ||
            !fs::is_regular_file(path)
        ) {
            throw invalid_argument(
                "Choose a file inside samples"
            );
        }

        Args v{
            a,
            path.string()
        };

        if (a == "compress") {
            v.push_back(get("target"));
        }

        return v;
    }

    throw invalid_argument(
        "Unsupported action"
    );
}


// ==========================================
// OPERATING SYSTEM PROCESS EXECUTION
// ==========================================

json execute(Args v) {
    if (v[0] == "files-list" || v[0] == "files-delete") return localFileJob(v);
    const size_t outputLimit = v[0] == "explore" || v[0] == "github" ? 8 * 1024 * 1024 : 262144;

    v.insert(
        v.begin(),
        fs::read_symlink(
            "/proc/self/exe"
        ).parent_path().string() + "/bytefetch"
    );

    vector<char*> argv;

    for (auto& s : v) {
        argv.push_back(s.data());
    }

    argv.push_back(nullptr);

    int p[2];

    if (pipe2(p, O_CLOEXEC)) {
        throw runtime_error("Pipe failed");
    }

    auto parent = getpid();

    auto pid = fork();

    if (pid == 0) {

        if (
            prctl(PR_SET_PDEATHSIG, SIGTERM) ||
            getppid() != parent
        ) {
            _exit(125);
        }

        if (
            dup2(p[1], 1) < 0 ||
            dup2(p[1], 2) < 0
        ) {
            _exit(126);
        }

        execv(argv[0], argv.data());

        _exit(127);
    }

    close(p[1]);

    if (pid < 0) {

        close(p[0]);

        throw runtime_error(
            "Process creation failed"
        );
    }

    string out;

    bool truncated = false;

    char buf[8192];

    for (;;) {

        auto n = read(
            p[0],
            buf,
            sizeof(buf)
        );

        if (n < 0 && errno == EINTR) {
            continue;
        }

        if (n <= 0) break;

        if (
            out.size() + static_cast<size_t>(n) <= outputLimit &&
            !truncated
        ) {

            out.append(buf, n);

        } else {

            truncated = true;
        }
    }

    close(p[0]);

    int status = 0;

    while (waitpid(pid, &status, 0) < 0) {

        if (errno != EINTR) {
            throw runtime_error(
                "Process wait failed"
            );
        }
    }

    bool ok =
        WIFEXITED(status) &&
        WEXITSTATUS(status) == 0;

    return {
        {"state", ok ? "done" : "failed"},
        {"output", out},
        {"truncated", truncated}
    };
}


// ==========================================
// LOCAL API SERVER
// ==========================================

int main(int argc, char** argv) {

    umask(0077);

    string token;

    ifstream random(
        "/dev/urandom",
        ios::binary
    );

    for (int i = 0; i < 48; i++) {

        int b = random.get();

        if (b < 0) return 1;

        token += "0123456789abcdef"[b % 16];
    }

    httplib::Server app;

    app.set_payload_max_length(32768);

    mutex guard;

    map<int, shared_future<json>> jobs;

    int next = 0;

    int port =
        argc == 2 &&
        string(argv[1]) == "--test"
        ? 0 : 8787;

    auto ready = [](auto& f) {

        return f.wait_for(0ms)
            == future_status::ready;
    };

    auto route = [&](
        const httplib::Request& req,
        httplib::Response& res
    ) {

        auto send = [&](int code, json j) {

            res.status = code;

            res.set_header(
                "Cache-Control",
                "no-store"
            );

            res.set_content(
                j.dump(
                    -1,
                    ' ',
                    false,
                    json::error_handler_t::replace
                ),
                "application/json"
            );
        };

        string host =
            "127.0.0.1:" + to_string(port);

        // Restrict access to the local address

        if (
            req.get_header_value("Host") != host ||
            (
                req.has_header("Origin") &&
                req.get_header_value("Origin")
                    != "http://" + host
            )
        ) {
            return send(
                403,
                {{"error", "Local requests only"}}
            );
        }

        // Public health check

        if (req.path == "/api/health") {

            return send(
                200,
                {
                    {"status", "ready"},
                    {"version", "0.10"}
                }
            );
        }

        // Session authentication

        if (
            req.get_header_value("Authorization")
                != "Bearer " + token
        ) {
            return send(
                401,
                {{"error", "Token required"}}
            );
        }

        try {

            // Retrieve download history

            if (req.path == "/api/queue") {

                return send(
                    200,
                    queueList()
                );
            }

            lock_guard hold(guard);

            // Start an asynchronous operation

            if (req.method == "POST") {

                if (
                    req.get_header_value(
                        "Content-Type"
                    ).find("application/json") != 0
                ) {
                    return send(
                        415,
                        {{"error", "Use JSON"}}
                    );
                }

                auto args = command(
                    json::parse(req.body)
                );

                int active = 0;

                for (auto& [id, f] : jobs) {

                    if (!ready(f)) {
                        ++active;
                    }
                }

                if (args[0] == "files-delete" && active != 0) {
                    return send(409, {{"error","Wait for active ByteFetch operations to finish before deleting a file"}});
                }

                if (
                    active >= 4 ||
                    (
                        active >= 3 &&
                        args[0] != "queue"
                    )
                ) {
                    return send(
                        429,
                        {{"error", "Busy"}}
                    );
                }

                // Limit completed job history in RAM

                if (jobs.size() >= 64) {

                    auto it = jobs.begin();

                    while (!ready(it->second)) {
                        ++it;
                    }

                    jobs.erase(it);
                }

                if (args[0] == "files-delete") {
                    // Run under the API mutex so no new API operation starts during deletion.
                    promise<json> completed;
                    completed.set_value(localFileJob(args));
                    jobs.emplace(++next, completed.get_future().share());
                } else {
                    jobs.emplace(
                        ++next,
                        async(launch::async, execute, move(args)).share()
                    );
                }

                return send(
                    202,
                    {{"job", next}}
                );
            }

            // Retrieve operation status

            auto it = jobs.find(
                stoi(req.matches[1].str())
            );

            if (it == jobs.end()) {

                return send(
                    404,
                    {{"error", "Unknown job"}}
                );
            }

            if (!ready(it->second)) {

                return send(
                    200,
                    {{"state", "running"}}
                );
            }

            send(
                200,
                it->second.get()
            );

        } catch (const json::exception&) {

            send(
                400,
                {{"error", "Check JSON fields and string values"}}
            );

        } catch (const invalid_argument& e) {

            send(
                400,
                {{"error", e.what()}}
            );

        } catch (const exception&) {

            send(
                500,
                {{"error", "Operation unavailable"}}
            );
        }
    };

    // Register endpoints

    app.Get("/api/health", route);

    app.Get("/api/queue", route);

    app.Get(
        R"(/api/jobs/([0-9]{1,9}))",
        route
    );

    app.Post("/api/jobs", route);

    // Start server

    if (!port) {

        port = app.bind_to_any_port(
            "127.0.0.1"
        );

    } else if (
        !app.bind_to_port(
            "127.0.0.1",
            port
        )
    ) {

        cerr << "Port 8787 busy\n";

        return 1;
    }

    if (port <= 0) return 1;

    cout
        << "http://127.0.0.1:"
        << port
        << "/api/health"
        << endl
        << "Token: "
        << token
        << endl;

    return app.listen_after_bind() ? 0 : 1;
}
