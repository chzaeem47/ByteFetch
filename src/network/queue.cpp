#include "queue.hpp"

#include <curl/curl.h>
#include <sqlite3.h>

#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#include <fcntl.h>

#include <chrono>
#include <thread>
#include <cstdio>
#include <filesystem>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <vector>
#include <string>
#include <strings.h>

namespace bytefetch {

namespace {

using namespace std;
namespace fs = std::filesystem;

using Rows = vector<vector<string>>;

struct Database {

    sqlite3* db = nullptr;

    ~Database() {
        sqlite3_close(db);
    }

    Rows query(
        const string& sql,
        initializer_list<string> args = {}
    ) {

        sqlite3_stmt* raw = nullptr;

        if (sqlite3_prepare_v2(
            db, sql.c_str(), -1, &raw, nullptr
        ) != SQLITE_OK) {
            throw runtime_error(sqlite3_errmsg(db));
        }

        unique_ptr<
            sqlite3_stmt,
            decltype(&sqlite3_finalize)
        > statement(raw, sqlite3_finalize);

        int i = 0;

        for (const auto& arg : args) {

            if (sqlite3_bind_text(
                raw, ++i, arg.c_str(),
                -1, SQLITE_TRANSIENT
            ) != SQLITE_OK) {
                throw runtime_error(sqlite3_errmsg(db));
            }
        }

        Rows result;
        int rc;

        while ((rc = sqlite3_step(raw)) == SQLITE_ROW) {

            auto& row = result.emplace_back();

            for (int j = 0;
                 j < sqlite3_column_count(raw);
                 ++j) {

                auto value = sqlite3_column_text(raw, j);

                row.emplace_back(
                    value
                    ? reinterpret_cast<const char*>(value)
                    : ""
                );
            }
        }

        if (rc != SQLITE_DONE) {
            throw runtime_error(sqlite3_errmsg(db));
        }

        return result;
    }
};

struct Descriptor {

    int fd;

    ~Descriptor() {
        if (fd >= 0) close(fd);
    }
};

string part(const string& id) {
    return "downloads/.queue/" + id + ".part";
}

struct Transfer {

    Database& db;

    string id;
    string oldTag;
    string tag;
    string range;

    int fd;

    long long offset;
    long long expected = -1;
    long long received = 0;

    long status = 0;

    bool started = false;
    bool reset = false;
    bool stopped = false;

    chrono::steady_clock::time_point next{};

    bool active() {

        return !db.query(
            "SELECT 1 FROM jobs "
            "WHERE id=? AND state='running'",
            {id}
        ).empty();
    }

    static int progress(
        void* ptr,
        curl_off_t,
        curl_off_t,
        curl_off_t,
        curl_off_t
    ) noexcept {

        auto& t = *static_cast<Transfer*>(ptr);

        try {

            auto now = chrono::steady_clock::now();

            if (now >= t.next) {

                t.next = now + chrono::milliseconds(150);
                t.stopped = !t.active();
            }

            return t.stopped;

        } catch (...) {
            return 1;
        }
    }

    static size_t header(
        char* data,
        size_t a,
        size_t b,
        void* ptr
    ) noexcept {

        try {

            auto& t = *static_cast<Transfer*>(ptr);

            string h(data, a * b);

            if (h.starts_with("HTTP/")) {

                t.tag.clear();
                t.range.clear();
                t.status = 0;

                sscanf(
                    h.c_str(),
                    "HTTP/%*s %ld",
                    &t.status
                );
            }

            auto pos = h.find(':');

            if (pos != string::npos) {

                string key = h.substr(0, pos);
                string value = h.substr(pos + 1);

                value.erase(
                    0, value.find_first_not_of(" \t")
                );

                value.erase(
                    value.find_last_not_of(" \r\n\t") + 1
                );

                if (!strcasecmp(key.c_str(), "etag")) {
                    t.tag = value;
                }

                if (!strcasecmp(
                    key.c_str(), "content-range"
                )) {
                    t.range = value;
                }
            }

            return a * b;

        } catch (...) {
            return 0;
        }
    }

    bool begin() {

        if (started) return true;

        if (!active()) {
            stopped = true;
            return false;
        }

        if (offset) {

            long long lo, hi, total;
            char extra;

            if (
                status != 206 ||
                tag != oldTag ||
                sscanf(
                    range.c_str(),
                    "bytes %lld-%lld/%lld%c",
                    &lo, &hi, &total, &extra
                ) != 3 ||
                lo != offset ||
                total <= offset ||
                hi != total - 1
            ) {
                reset = true;
                return false;
            }

            expected = total - offset;

        } else {

            if (status != 200) return false;

            if (
                tag.size() < 2 ||
                tag.front() != '"' ||
                tag.back() != '"' ||
                tag.find_first_of("\r\n") != string::npos
            ) {
                tag.clear();
            }

            db.query(
                "UPDATE jobs SET etag=? WHERE id=?",
                {tag, id}
            );
        }

        started = true;
        return true;
    }

    static size_t body(
        char* data,
        size_t a,
        size_t b,
        void* ptr
    ) noexcept {

        try {

            auto& t = *static_cast<Transfer*>(ptr);

            size_t n = a * b;

            if (
                !t.begin() ||
                (t.expected >= 0 &&
                 static_cast<long long>(n) >
                 t.expected - t.received)
            ) {
                return 0;
            }

            size_t done = 0;

            while (done < n) {

                auto wrote = write(
                    t.fd,
                    data + done,
                    n - done
                );

                if (wrote <= 0) return 0;

                done += wrote;
            }

            t.received += done;

            return done;

        } catch (...) {
            return 0;
        }
    }
};

bool downloadJob(
    Database& db,
    const vector<string>& job
) {

    const auto& id = job[0];

    string path = part(id);
    string dest = "downloads/" + job[2];

    if (fs::exists(dest)) {
        throw runtime_error("Filename already exists");
    }

    for (int attempt = 1; attempt <= 3; ++attempt) {

        auto rows = db.query(
            "SELECT etag FROM jobs "
            "WHERE id=? AND state='running'",
            {id}
        );

        if (rows.empty()) return true;

        Descriptor file{
            open(
                path.c_str(),
                O_CREAT | O_WRONLY | O_NOFOLLOW,
                0600
            )
        };

        if (file.fd < 0) {
            throw runtime_error("Cannot open partial file");
        }

        string tag = rows[0][0];

        if (tag.empty() && ftruncate(file.fd, 0)) {
            throw runtime_error("Cannot restart download");
        }

        auto offset = lseek(file.fd, 0, SEEK_END);

        if (offset < 0) {
            throw runtime_error("Cannot seek file");
        }

        Transfer t{
            db, id, tag, "", "", file.fd, offset
        };

        unique_ptr<CURL, decltype(&curl_easy_cleanup)>
            handle(curl_easy_init(), curl_easy_cleanup);

        auto c = handle.get();

        if (!c) {
            throw runtime_error("Curl initialization failed");
        }

        auto set = [&](CURLoption opt, auto value) {

            if (curl_easy_setopt(c, opt, value) != CURLE_OK) {
                throw runtime_error("Curl configuration failed");
            }
        };

        set(CURLOPT_URL, job[1].c_str());
        set(CURLOPT_PROTOCOLS_STR, "http,https");

        set(
            CURLOPT_REDIR_PROTOCOLS_STR,
            job[1].starts_with("https:")
            ? "https"
            : "http,https"
        );

        set(CURLOPT_FOLLOWLOCATION, 1L);
        set(CURLOPT_MAXREDIRS, 5L);
        set(CURLOPT_CONNECTTIMEOUT, 15L);
        set(CURLOPT_LOW_SPEED_LIMIT, 1L);
        set(CURLOPT_LOW_SPEED_TIME, 30L);
        set(CURLOPT_USERAGENT, "ByteFetch/0.7");

        set(CURLOPT_WRITEFUNCTION, &Transfer::body);
        set(CURLOPT_WRITEDATA, &t);

        set(CURLOPT_HEADERFUNCTION, &Transfer::header);
        set(CURLOPT_HEADERDATA, &t);

        set(CURLOPT_NOPROGRESS, 0L);

        set(
            CURLOPT_XFERINFOFUNCTION,
            &Transfer::progress
        );

        set(CURLOPT_XFERINFODATA, &t);

        unique_ptr<
            curl_slist,
            decltype(&curl_slist_free_all)
        > headers(nullptr, curl_slist_free_all);

        if (offset) {

            headers.reset(
                curl_slist_append(
                    nullptr,
                    ("If-Range: " + tag).c_str()
                )
            );

            if (!headers) throw bad_alloc();

            set(CURLOPT_HTTPHEADER, headers.get());

            set(
                CURLOPT_RANGE,
                (to_string(offset) + "-").c_str()
            );
        }

        cout << "\n[DOWNLOAD] #" << id
             << " " << job[2]
             << "\nAttempt: " << attempt
             << "\nStarting byte: " << offset
             << endl;

        auto rc = curl_easy_perform(c);

        if (t.stopped || !t.active()) {
            return true;
        }

        if (
            rc == CURLE_OK &&
            t.begin() &&
            (t.expected < 0 ||
             t.received == t.expected)
        ) {

            if (fsync(file.fd)) {
                throw runtime_error("File sync failed");
            }

            db.query("BEGIN IMMEDIATE");

            try {

                if (t.active()) {

                    if (link(
                        path.c_str(),
                        dest.c_str()
                    )) {
                        throw runtime_error(
                            "Cannot save without overwriting"
                        );
                    }

                    db.query(
                        "UPDATE jobs "
                        "SET state='done',bytes=? "
                        "WHERE id=?",
                        {to_string(offset + t.received), id}
                    );
                }

                db.query("COMMIT");

            } catch (...) {

                db.query("ROLLBACK");
                throw;
            }

            if (
                fs::exists(dest) &&
                fs::equivalent(path, dest)
            ) {

                fs::remove(path);

                cout << "[COMPLETED] "
                     << dest << endl;
            }

            return true;
        }

        cerr << "HTTP " << t.status
             << " | " << curl_easy_strerror(rc)
             << endl;

        if (
            offset &&
            (t.reset ||
             t.status == 416 ||
             t.status == 200)
        ) {

            db.query(
                "UPDATE jobs SET etag='' WHERE id=?",
                {id}
            );
        }

        if (
            t.status >= 400 &&
            t.status < 500 &&
            t.status != 408 &&
            t.status != 429 &&
            t.status != 416
        ) {
            break;
        }

        if (attempt < 3) {

            cout << "[RETRY] Retrying download..."
                 << endl;

            this_thread::sleep_for(
                chrono::seconds(attempt)
            );
        }
    }

    return false;
}

}

void queueCommand(int argc, char** argv) {

    if (argc < 3) {
        throw runtime_error("Run bytefetch --help");
    }

    umask(0077);

    fs::create_directories("downloads/.queue");

    Database db;

    if (sqlite3_open(
        "downloads/.queue/history.db",
        &db.db
    ) != SQLITE_OK) {
        throw runtime_error("Cannot open queue database");
    }

    sqlite3_busy_timeout(db.db, 5000);

    db.query(
        "CREATE TABLE IF NOT EXISTS jobs("
        "id INTEGER PRIMARY KEY AUTOINCREMENT,"
        "url TEXT,"
        "name TEXT,"
        "state TEXT DEFAULT 'queued',"
        "etag TEXT DEFAULT '',"
        "bytes INTEGER DEFAULT 0)"
    );

    string cmd = argv[2];

    if (cmd == "add" && argc == 5) {

        string url = argv[3];
        string name = argv[4];

        if (
            !(url.starts_with("http://") ||
              url.starts_with("https://")) ||
            name.empty() ||
            name.size() > 240 ||
            name[0] == '.' ||
            name.find_first_not_of(
                "abcdefghijklmnopqrstuvwxyz"
                "ABCDEFGHIJKLMNOPQRSTUVWXYZ"
                "0123456789._- "
            ) != string::npos
        ) {
            throw runtime_error(
                "Use a valid URL and simple filename"
            );
        }

        if (fs::exists("downloads/" + name)) {
            throw runtime_error("Choose an unused filename");
        }

        db.query(
            "INSERT INTO jobs(url,name) VALUES(?,?)",
            {url, name}
        );

        cout << "[QUEUED] #"
             << sqlite3_last_insert_rowid(db.db)
             << " " << name << endl;
    }

    else if (cmd == "list" && argc == 3) {

        cout << "\nID\tSTATE\t\tBYTES\t\tNAME\n";

        for (auto& r : db.query(
            "SELECT id,state,bytes,name "
            "FROM jobs ORDER BY id"
        )) {

            error_code ec;

            auto size = fs::file_size(part(r[0]), ec);

            cout << r[0] << '\t'
                 << r[1] << "\t\t"
                 << (ec ? r[2] : to_string(size))
                 << "\t\t"
                 << r[3] << '\n';
        }
    }

    else if (
        argc == 4 &&
        (cmd == "pause" ||
         cmd == "resume" ||
         cmd == "cancel")
    ) {

        string id = argv[3];

        if (
            id.empty() ||
            id.find_first_not_of("0123456789")
                != string::npos ||
            id[0] == '0'
        ) {
            throw runtime_error("Invalid job ID");
        }

        if (cmd == "pause") {

            db.query(
                "UPDATE jobs SET state='paused' "
                "WHERE id=? AND state IN "
                "('queued','running')",
                {id}
            );
        }

        if (cmd == "resume") {

            db.query(
                "UPDATE jobs SET state='queued' "
                "WHERE id=? AND state IN "
                "('paused','failed')",
                {id}
            );
        }

        if (cmd == "cancel") {

            db.query(
                "UPDATE jobs SET state='cancelled' "
                "WHERE id=? AND state IN "
                "('queued','running','paused','failed')",
                {id}
            );
        }

        if (!sqlite3_changes(db.db)) {
            throw runtime_error(
                "Invalid ID or state for " + cmd
            );
        }

        if (cmd == "cancel") {
            fs::remove(part(id));
        }

        cout << "[OK] " << cmd << " #" << id << endl;
    }

    else if (cmd == "run" && argc == 3) {

        Descriptor lock{
            open(
                "downloads/.queue/lock",
                O_CREAT | O_RDWR,
                0600
            )
        };

        if (
            lock.fd < 0 ||
            flock(lock.fd, LOCK_EX | LOCK_NB)
        ) {
            throw runtime_error(
                "Another queue runner is active"
            );
        }

        for (auto& r : db.query(
            "SELECT id,name FROM jobs "
            "WHERE state='running'"
        )) {

            error_code ec;

            if (fs::equivalent(
                part(r[0]),
                "downloads/" + r[1],
                ec
            )) {

                db.query(
                    "UPDATE jobs "
                    "SET state='done',bytes=? "
                    "WHERE id=? AND state='running'",
                    {
                        to_string(fs::file_size(part(r[0]))),
                        r[0]
                    }
                );

                fs::remove(part(r[0]));
            }
        }

        db.query(
            "UPDATE jobs SET state='queued' "
            "WHERE state='running'"
        );

        bool failed = false;

        while (true) {

            auto rows = db.query(
                "SELECT id,url,name FROM jobs "
                "WHERE state='queued' "
                "ORDER BY id LIMIT 1"
            );

            if (rows.empty()) break;

            auto id = rows[0][0];

            db.query(
                "UPDATE jobs SET state='running' "
                "WHERE id=? AND state='queued'",
                {id}
            );

            if (!sqlite3_changes(db.db)) continue;

            try {

                if (downloadJob(db, rows[0])) {
                    continue;
                }

            } catch (const exception& e) {

                cerr << e.what() << endl;
            }

            db.query(
                "UPDATE jobs SET state='failed' "
                "WHERE id=? AND state='running'",
                {id}
            );

            failed = true;
        }

        if (failed) {
            throw runtime_error(
                "Some jobs failed. Check queue list."
            );
        }

        cout << "\nQueue processing finished.\n";
    }

    else {

        throw runtime_error("Run bytefetch --help");
    }
}

}
