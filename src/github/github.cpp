#include "worker_pool.hpp"
#include <chrono>
#include <set>
#include "github.hpp"

#include <curl/curl.h>
#include <nlohmann/json.hpp>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <regex>
#include <stdexcept>
#include <vector>

namespace bytefetch {

namespace {

namespace fs = std::filesystem;

using Json = nlohmann::json;
using Error = std::runtime_error;
using std::string;

constexpr size_t limit = 64ULL << 20;

// Receive HTTP response
size_t receive(
    char* p,
    size_t size,
    size_t count,
    void* user
) noexcept {

    auto& data = *static_cast<string*>(user);

    size_t n = size * count;

    if (n > limit - data.size()) {
        return 0;
    }

    try {
        data.append(p, n);
    }
    catch (...) {
        return 0;
    }

    return n;
}

// Perform HTTPS GET request
string get(const string& url) {

    string data;

    std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> h(
        curl_easy_init(),
        curl_easy_cleanup
    );

    if (!h) {
        throw Error("Cannot start curl");
    }

    auto set = [&](CURLoption key, auto value) {

        auto rc = curl_easy_setopt(
            h.get(),
            key,
            value
        );

        if (rc != CURLE_OK) {
            throw Error(curl_easy_strerror(rc));
        }
    };

    set(CURLOPT_URL, url.c_str());

    if (const char* ca = std::getenv("SSL_CERT_FILE");
        ca && *ca) {

        set(CURLOPT_CAINFO, ca);
    }

    set(CURLOPT_PROTOCOLS_STR, "https");
    set(CURLOPT_FOLLOWLOCATION, 1L);
    set(CURLOPT_REDIR_PROTOCOLS_STR, "https");
    set(CURLOPT_MAXREDIRS, 5L);
    set(CURLOPT_NOSIGNAL, 1L);
    set(CURLOPT_USERAGENT, "ByteFetch/0.6");
    set(CURLOPT_CONNECTTIMEOUT, 15L);
    set(CURLOPT_TIMEOUT, 120L);

    set(CURLOPT_WRITEFUNCTION, &receive);
    set(CURLOPT_WRITEDATA, &data);

    auto rc = curl_easy_perform(h.get());

    if (rc == CURLE_WRITE_ERROR) {
        throw Error(
            "Response too large or memory unavailable"
        );
    }

    if (rc != CURLE_OK) {
        throw Error(curl_easy_strerror(rc));
    }

    long status = 0;

    curl_easy_getinfo(
        h.get(),
        CURLINFO_RESPONSE_CODE,
        &status
    );

    if (status == 403 || status == 429) {
        throw Error(
            "GitHub access denied or rate limited. "
            "Try again later."
        );
    }

    if (status != 200) {
        throw Error(
            "GitHub HTTP " + std::to_string(status)
        );
    }

    return data;
}

// Encode URLs containing spaces or special characters
string encode(
    const string& s,
    bool path = false
) {

    static const char hex[] = "0123456789ABCDEF";

    string out;

    for (unsigned char c : s) {

        if (
            (c >= 'a' && c <= 'z') ||
            (c >= 'A' && c <= 'Z') ||
            (c >= '0' && c <= '9') ||
            c == '_' ||
            c == '-' ||
            c == '.' ||
            c == '~' ||
            (path && c == '/')
        ) {

            out += c;
        }

        else {

            out += '%';
            out += hex[c >> 4];
            out += hex[c & 15];
        }
    }

    return out;
}

// Validate file and directory paths
void check(const string& path) {

    if (
        path.empty() ||
        path.front() == '/' ||
        path.ends_with('/') ||
        path.find("//") != string::npos ||
        path.find('\\') != string::npos
    ) {

        throw Error("Invalid relative path");
    }

    for (unsigned char c : path) {

        if (c < 32 || c == 127) {
            throw Error("Invalid filename");
        }
    }

    for (const auto& part : fs::path(path)) {

        if (part == "." || part == "..") {
            throw Error("Unsafe path");
        }
    }
}

// Supported GitHub operations
enum class Action {

    list,
    file,
    folder
};

// Main GitHub engine
void run(
    string url,
    const string& branch,
    string target,
    Action action
) {

    // Remove trailing slashes
    while (url.ends_with('/')) {
        url.pop_back();
    }

    // Support repository URLs ending in .git
    if (url.ends_with(".git")) {
        url.resize(url.size() - 4);
    }

    std::smatch match;

    if (!std::regex_match(
            url,
            match,
            std::regex(
                R"(^https://github\.com/([A-Za-z0-9_-]+)/([A-Za-z0-9_.-]+)$)"
            )
        )) {

        throw Error(
            "Use https://github.com/owner/repo "
            "and specify the path separately"
        );
    }

    string repo =
        match[1].str() + "/" + match[2].str();

    check(repo);

    while (target.ends_with('/')) {
        target.pop_back();
    }

    if (!target.empty() || action != Action::list) {
        check(target);
    }

    // GitHub API endpoint
    string api =
        "https://api.github.com/repos/" + repo;

    string query =
        api + "/commits?per_page=1";

    // Optional branch selection
    if (!branch.empty()) {
        query += "&sha=" + encode(branch);
    }

    // Retrieve latest commit
    auto commits = Json::parse(get(query));

    auto& latest = commits.at(0);

    string commit = latest.at("sha");

    // Resolve redirected GitHub repositories
    string canonical = latest.at("html_url");

    std::smatch resolved;

    if (!std::regex_match(canonical, resolved,
        std::regex(R"(^https://github[.]com/([A-Za-z0-9_-]+/[A-Za-z0-9_.-]+)/commit/[0-9a-fA-F]+$)")))
        throw Error("Invalid GitHub commit URL");

    repo = resolved[1].str();

    check(repo);

    api = "https://api.github.com/repos/" + repo;

    string tree =
        latest.at("commit")
              .at("tree")
              .at("sha");

    // Retrieve repository structure
    auto index = Json::parse(
        get(
            api +
            "/git/trees/" +
            tree +
            "?recursive=1"
        )
    );

    if (index.at("truncated").get<bool>()) {

        throw Error(
            "GitHub returned a partial tree. "
            "Stopping to avoid missing files."
        );
    }

    std::cout << repo
              << " @ "
              << commit.substr(0, 10)
              << '\n';

    string prefix =
        target.empty() ? "" : target + "/";

    std::vector<std::pair<string, size_t>> files;

    size_t shown = 0;
    size_t total = 0;

    // Search repository entries
    for (const auto& entry : index.at("tree")) {

        string path = entry.at("path");

        if (
            action == Action::file
                ? path != target
                : !path.starts_with(prefix)
        ) {
            continue;
        }

        check(path);

        string type = entry.at("type");
        string mode = entry.at("mode");

        bool regular =
            type == "blob" &&
            (mode == "100644" ||
             mode == "100755");

        // Repository exploration
        if (action == Action::list) {

            if (
                path.find('/', prefix.size())
                != string::npos
            ) {
                continue;
            }

            std::cout
                << (type == "tree"
                    ? "[DIR] "
                    : regular
                        ? "[FILE] "
                        : "[OTHER] ")
                << path
                << '\n';

            ++shown;

            continue;
        }

        if (type == "tree") {
            continue;
        }

        if (!regular) {

            throw Error(
                "Unsupported symlink or submodule: "
                + path
            );
        }

        auto size = entry.at("size").get<size_t>();

        // Initial resource limits
        if (
            size > limit ||
            size > (2ULL << 30) - total ||
            files.size() >= 1000
        ) {

            throw Error(
                "Limit: 64 MiB per file, "
                "2 GiB total, 1000 files"
            );
        }

        total += size;

        files.emplace_back(path, size);
    }

    // Finish repository exploration
    if (action == Action::list) {

        if (!shown) {
            throw Error("Folder missing or empty");
        }

        std::cout << "Shown: "
                  << shown
                  << '\n';

        return;
    }

    if (files.empty()) {

        throw Error(
            "No matching files. "
            "Check the path and command."
        );
    }

    // Prepare downloads directory
    fs::create_directories("downloads");

    if (
        fs::is_symlink("downloads") ||
        fs::space("downloads").available < total
    ) {

        throw Error(
            "Check the downloads folder and free space"
        );
    }

    // Create a unique output directory
    char dest[] = "downloads/GitHub-XXXXXX";

    if (!mkdtemp(dest)) {

        throw Error("Cannot create output folder");
    }

    try {

        const char* env =
            std::getenv("BYTEFETCH_WORKERS");

        string setting = env ? env : "4";

        if (
            setting.size() != 1 ||
            setting[0] < '1' ||
            setting[0] > '8'
        ) {

            throw Error(
                "BYTEFETCH_WORKERS must be 1 to 8"
            );
        }

        size_t workers = std::min(
            files.size(),
            size_t(setting[0] - '0')
        );

        std::cout << "Workers: "
                  << workers
                  << '\n';

        // Prepare output directories
        std::set<string> seen;

        for (const auto& f : files) {

            if (!seen.insert(f.first).second) {
                throw Error("Duplicate path");
            }

            fs::create_directories(
                (fs::path(dest) / f.first).parent_path()
            );
        }

        auto start =
            std::chrono::steady_clock::now();

        std::mutex log;

        // Parallel GitHub downloads
        parallelJobs(
            files.size(),
            workers,
            [&](size_t i) {

                const auto& [path, size] = files[i];

                auto body = get(
                    "https://raw.githubusercontent.com/" +
                    repo +
                    "/" +
                    commit +
                    "/" +
                    encode(path, true)
                );

                if (body.size() != size) {

                    throw Error(
                        "Size mismatch or Git LFS: " + path
                    );
                }

                auto output =
                    fs::path(dest) / path;

                if (fs::exists(output)) {

                    throw Error(
                        "Duplicate file: " + path
                    );
                }

                std::ofstream out;

                out.exceptions(
                    std::ios::failbit |
                    std::ios::badbit
                );

                out.open(
                    output,
                    std::ios::binary
                );

                out.write(
                    body.data(),
                    body.size()
                );

                out.close();

                // Synchronize console output
                std::lock_guard guard(log);

                std::cout
                    << "[OK] "
                    << path
                    << " ("
                    << size
                    << " bytes)\n";
            }
        );

        std::chrono::duration<double> elapsed =
            std::chrono::steady_clock::now() - start;

        std::cout
            << "Transfer time: "
            << elapsed.count()
            << " seconds\n";

    } catch (...) {

        // Clean up incomplete downloads
        std::error_code ec;

        fs::remove_all(dest, ec);

        if (ec) {

            std::cerr
                << "Incomplete output in "
                << dest
                << '\n';
        }

        throw;
    }

    std::cout << "Files downloaded: "
              << files.size()
              << "\nSaved in: "
              << dest
              << '\n';
}

} // namespace

// Explore repository
void githubExplore(
    const string& u,
    const string& b,
    const string& p
) {

    run(u, b, p, Action::list);
}

// Download individual file
void githubDownloadFile(
    const string& u,
    const string& b,
    const string& p
) {

    run(u, b, p, Action::file);
}

// Download complete folder
void githubDownloadFolder(
    const string& u,
    const string& b,
    const string& p
) {

    run(u, b, p, Action::folder);
}

}