#include "http.hpp"
#include <curl/curl.h>
#include <curl/header.h>
#include <unistd.h>
#include <algorithm>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <stdexcept>
#include <string_view>

namespace bytefetch {
namespace {
using Clock = std::chrono::steady_clock;
using Error = std::runtime_error;
struct Transfer {
    CURL* curl = curl_easy_init();
    FILE* file = nullptr;
    char path[64] = "downloads/.bytefetch-XXXXXX";
    bool temporary = false, refused = false;
    curl_off_t bytes = 0;
    Clock::time_point start = Clock::now(), last = start;
    Transfer() { if (!curl) throw Error("Cannot create HTTP handle"); }
    Transfer(const Transfer&) = delete;
    ~Transfer() {
        if (file) std::fclose(file);
        if (temporary) unlink(path);
        curl_easy_cleanup(curl);
    }
    long status() const {
        long code = 0;
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &code);
        return code;
    }
    template<class T> void option(CURLoption key, T value) {
        auto rc = curl_easy_setopt(curl, key, value);
        if (rc != CURLE_OK) throw Error(curl_easy_strerror(rc));
    }
    void setup(const std::string& url) {
        option(CURLOPT_URL, url.c_str());
        option(CURLOPT_PROTOCOLS_STR, "http,https");
        option(CURLOPT_REDIR_PROTOCOLS_STR, url.starts_with("https:") ? "https" : "http,https");
        option(CURLOPT_FOLLOWLOCATION, 1L);
        option(CURLOPT_MAXREDIRS, 6L);
        option(CURLOPT_USERAGENT, "ByteFetch/0.2");
        option(CURLOPT_CONNECTTIMEOUT, 15L);
        option(CURLOPT_LOW_SPEED_LIMIT, 1L);
        option(CURLOPT_LOW_SPEED_TIME, 45L);
        option(CURLOPT_NOSIGNAL, 1L);
        option(CURLOPT_WRITEFUNCTION, &Transfer::write);
        option(CURLOPT_WRITEDATA, this);
    }
    static size_t write(char* data, size_t size, size_t count, void* ctx) {
        auto& t = *static_cast<Transfer*>(ctx);
        size_t n = size * count;
        // A probe must never silently turn into a full download.
        if (t.status() != (t.file ? 200 : 206) || (!t.file && n > 1 - size_t(t.bytes))) {
            t.refused = true;
            return 0;
        }
        size_t saved = t.file ? std::fwrite(data, 1, n, t.file) : n;
        t.bytes += saved;
        return saved;
    }
    static int progress(void* ctx, curl_off_t total, curl_off_t now, curl_off_t, curl_off_t) {
        auto& t = *static_cast<Transfer*>(ctx);
        auto time = Clock::now();
        if (!now || time - t.last < std::chrono::milliseconds(250)) return 0;
        t.last = time;
        double rate = now / std::chrono::duration<double>(time - t.start).count();
        std::fprintf(stderr, "\r%.2f MiB | %.2f MiB/s", now/1048576., rate/1048576.);
        if (total > 0)
            std::fprintf(stderr, " | %.1f%% | ETA %.0fs   ", 100.*now/total, std::ceil((total-now)/rate));
        else std::fprintf(stderr, " | total and ETA unknown   ");
        std::fflush(stderr);
        return 0;
    }
    void run() {
        start = last = Clock::now();
        auto result = curl_easy_perform(curl);
        if (result != CURLE_OK && !(refused && result == CURLE_WRITE_ERROR))
            throw Error(curl_easy_strerror(result));
        if (status() != 200 && status() != 206)
            throw Error("HTTP " + std::to_string(status()));
    }
};
std::string urlName(CURL* curl) {
    char* raw = nullptr;
    curl_easy_getinfo(curl, CURLINFO_EFFECTIVE_URL, &raw);
    std::unique_ptr<CURLU, decltype(&curl_url_cleanup)> url(curl_url(), curl_url_cleanup);
    char* path = nullptr;
    if (!url || !raw || curl_url_set(url.get(), CURLUPART_URL, raw, 0)
        || curl_url_get(url.get(), CURLUPART_PATH, &path, 0)) return "download.bin";
    std::string name = std::filesystem::path(path).filename().string();
    curl_free(path);
    for (auto& c : name) if ((unsigned char)c < 32 || c == 127 || c == '\\') c = '_';
    if (name.empty() || name[0] == '.' || name.size() > 240) return "download.bin";
    return name;
}
}
void probe(const std::string& url) {
    Transfer t;
    t.setup(url);
    t.option(CURLOPT_RANGE, "0-0");
    t.option(CURLOPT_TIMEOUT, 25L);
    t.run();
    std::printf("Filename: %s\nHTTP: %ld\n", urlName(t.curl).c_str(), t.status());
    if (t.status() == 200) {
        std::puts("Range support: no (server ignored request)");
        return;
    }
    curl_header* header = nullptr;
    if (t.refused || t.bytes != 1 ||
        curl_easy_header(t.curl, "Content-Range", 0, CURLH_HEADER, -1, &header) != CURLHE_OK)
        throw Error("Invalid partial response");
    std::string_view range(header->value);
    if (!range.starts_with("bytes 0-0/")) throw Error("Unexpected Content-Range");
    range.remove_prefix(10);
    long long total = 0;
    auto [end, ec] = std::from_chars(range.data(), range.data()+range.size(), total);
    if (ec != std::errc() || end != range.data()+range.size() || total < 1)
        throw Error("Unknown or invalid file size");
    std::printf("Range support: yes\nSize: %lld bytes\n", total);
}
void download(const std::string& url, const std::string& filename) {
    if (!filename.empty() && (filename[0] == '.' || filename.find_first_of("/\\") != std::string::npos
        || std::any_of(filename.begin(),filename.end(),[](unsigned char c){ return c < 32 || c == 127; })))
        throw Error("Use a plain filename, without a directory");
    Transfer t;
    t.setup(url);
    std::filesystem::create_directories("downloads");
    int fd = mkstemp(t.path);
    if (fd == -1) throw Error("Cannot create temporary download");
    t.temporary = true;
    t.file = fdopen(fd, "wb");
    if (!t.file) { close(fd); throw Error("Cannot open temporary download"); }
    t.option(CURLOPT_NOPROGRESS, 0L);
    t.option(CURLOPT_XFERINFOFUNCTION, &Transfer::progress);
    t.option(CURLOPT_XFERINFODATA, &t);
    t.run();
    if (t.status() != 200) throw Error("Expected a complete HTTP 200 response");
    int rc = std::fclose(t.file);
    t.file = nullptr;
    if (rc) throw Error("Could not finish writing file");
    std::string output = "downloads/" + (filename.empty() ? urlName(t.curl) : filename);
    // Publish the complete file without replacing any existing destination.
    if (link(t.path, output.c_str()) != 0)
        throw Error("Cannot save " + output + ". Check for an existing file or use another name.");
    std::printf("\nSaved %s (%lld bytes)\n", output.c_str(), static_cast<long long>(t.bytes));
}
}
