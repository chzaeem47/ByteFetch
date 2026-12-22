#include "explorer.hpp"

#include <curl/curl.h>
#include <curl/header.h>
#include <algorithm>
#include <charconv>
#include <cstdint>
#include <iomanip>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string_view>
#include <vector>

namespace bytefetch {

namespace {

using U = std::uint64_t;
using View = std::string_view;
using Error = std::runtime_error;

constexpr U maxIndex = 64ULL << 20;
constexpr U maxEntries = 500000;

// Convert HTTP size information into a number
U number(View text) {

    U n = 0;

    auto [end, error] = std::from_chars(
        text.data(),
        text.data() + text.size(),
        n
    );

    if (error != std::errc() ||
        end != text.data() + text.size()) {

        throw Error("Invalid HTTP range size");
    }

    return n;
}

// Remote file reader
class Remote {

private:

    std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> h{
        curl_easy_init(),
        curl_easy_cleanup
    };

    std::string body;
    std::string version;

    U limit = 0;

    long status() const {

        long code = 0;

        curl_easy_getinfo(
            h.get(),
            CURLINFO_RESPONSE_CODE,
            &code
        );

        return code;
    }

    std::string header(const char* name) const {

        curl_header* item = nullptr;

        if (curl_easy_header(
                h.get(),
                name,
                0,
                CURLH_HEADER,
                -1,
                &item
            ) != CURLHE_OK) {

            return {};
        }

        return item->value;
    }

    // Receive only the requested bytes
    static size_t receive(
        char* p,
        size_t size,
        size_t count,
        void* ctx
    ) noexcept {

        auto& r = *static_cast<Remote*>(ctx);

        auto n = size * count;

        if (r.status() != 206 ||
            n > r.limit - r.body.size()) {

            return 0;
        }

        try {

            r.body.append(p, n);

        } catch (...) {

            return 0;
        }

        return n;
    }

    template<typename T>
    void set(CURLoption key, T value) {

        auto rc = curl_easy_setopt(
            h.get(),
            key,
            value
        );

        if (rc != CURLE_OK) {

            throw Error(curl_easy_strerror(rc));
        }
    }

public:

    U total = 0;
    U transferred = 0;

    explicit Remote(const std::string& url) {

        if (!h) {

            throw Error("Cannot initialize curl");
        }

        if (!url.starts_with("https://") &&
            !url.starts_with("http://")) {

            throw Error("Provide a direct HTTP or HTTPS URL");
        }

        set(CURLOPT_URL, url.c_str());

        set(CURLOPT_PROTOCOLS_STR, "http,https");

        set(
            CURLOPT_REDIR_PROTOCOLS_STR,
            url.starts_with("https:")
                ? "https"
                : "http,https"
        );

        set(CURLOPT_FOLLOWLOCATION, 1L);
        set(CURLOPT_MAXREDIRS, 5L);

        set(CURLOPT_USERAGENT, "ByteFetch/0.3");

        set(CURLOPT_CONNECTTIMEOUT, 15L);
        set(CURLOPT_TIMEOUT, 90L);

        set(CURLOPT_WRITEFUNCTION, &Remote::receive);
        set(CURLOPT_WRITEDATA, this);
    }

    // Request a specific portion of a remote file
    std::string read(U offset, U length) {

        if (!length) {

            return {};
        }

        if (length > maxIndex ||
            (total && (
                offset > total ||
                length > total - offset
            ))) {

            throw Error("ZIP range exceeds file or memory limit");
        }

        limit = length;

        body.clear();

        std::string requested =
            std::to_string(offset) +
            "-" +
            std::to_string(offset + length - 1);

        set(CURLOPT_RANGE, requested.c_str());

        auto rc = curl_easy_perform(h.get());

        if (status() == 200) {

            throw Error(
                "Server ignored Range. Full download stopped."
            );
        }

        if (status() && status() != 206) {

            throw Error(
                "HTTP " + std::to_string(status())
            );
        }

        if (rc != CURLE_OK) {

            throw Error(curl_easy_strerror(rc));
        }

        std::string value = header("Content-Range");

        std::string start =
            "bytes " + requested + "/";

        if (!value.starts_with(start) ||
            body.size() != length) {

            throw Error("Incorrect partial response");
        }

        U size = number(
            View(value).substr(start.size())
        );

        auto tag = header("ETag");

        if (tag.empty()) {

            tag = header("Last-Modified");
        }

        if (size <= offset + length - 1 ||
            (total && (
                total != size ||
                version != tag
            ))) {

            throw Error(
                "Archive changed or invalid range. Retry."
            );
        }

        total = size;
        version = tag;
        transferred += length;

        return std::move(body);
    }
};

// Read little-endian ZIP fields
U field(
    View data,
    U pos,
    unsigned width = 2
) {

    if (pos > data.size() ||
        width > data.size() - pos) {

        throw Error("Truncated ZIP record");
    }

    U n = 0;

    for (unsigned i = 0; i < width; ++i) {

        n |= U(
            static_cast<unsigned char>(data[pos + i])
        ) << (8 * i);
    }

    return n;
}

// ZIP central directory information
struct Index {

    U count;
    U bytes;
    U offset;
};

// Locate the ZIP central directory
Index locate(Remote& remote) {

    remote.read(0, 1);

    if (remote.total < 22) {

        throw Error("Too short for a ZIP");
    }

    U base = remote.total - 22;

    auto tail = remote.read(base, 22);

    if (field(tail, 0, 4) != 0x06054b50 ||
        field(tail, 20) != 0) {

        U extra = std::min<U>(base, 65535);

        base -= extra;

        tail = remote.read(base, extra) + tail;
    }

    U pos = tail.size() - 22;

    while (
        field(tail, pos, 4) != 0x06054b50 ||
        field(tail, pos + 20) != tail.size() - pos - 22
    ) {

        if (!pos) {

            throw Error(
                "ZIP end record missing. Check the direct URL."
            );
        }

        --pos;
    }

    View end = View(tail).substr(pos);

    if (field(end, 4) ||
        field(end, 6) ||
        field(end, 8) != field(end, 10)) {

        throw Error("Multi-disk archives are unsupported");
    }

    U boundary = base + pos;

    Index z{
        field(end, 10),
        field(end, 12, 4),
        field(end, 16, 4)
    };

    // ZIP64 support
    if (z.count == 65535 ||
        z.bytes == 0xffffffff ||
        z.offset == 0xffffffff) {

        if (boundary < 20) {

            throw Error("Missing ZIP64 locator");
        }

        auto loc = remote.read(boundary - 20, 20);

        if (field(loc, 0, 4) != 0x07064b50 ||
            field(loc, 4, 4) ||
            field(loc, 16, 4) != 1) {

            throw Error(
                "Invalid or multi-disk ZIP64 locator"
            );
        }

        U off = field(loc, 8, 8);

        if (off > boundary - 20 ||
            boundary - 20 - off < 56) {

            throw Error("Invalid ZIP64 offset");
        }

        auto rec = remote.read(off, 56);

        if (field(rec, 0, 4) != 0x06064b50 ||
            field(rec, 4, 8) != boundary - 20 - off - 12 ||
            field(rec, 16, 4) ||
            field(rec, 20, 4) ||
            field(rec, 24, 8) != field(rec, 32, 8)) {

            throw Error("Invalid ZIP64 end record");
        }

        z = {
            field(rec, 32, 8),
            field(rec, 40, 8),
            field(rec, 48, 8)
        };

        boundary = off;
    }

    if (z.bytes > maxIndex ||
        z.count > maxEntries ||
        z.count > z.bytes / 46 ||
        z.offset > boundary ||
        z.bytes > boundary - z.offset) {

        throw Error(
            "Invalid or oversized ZIP directory "
            "(64 MiB / 500000 entries max)"
        );
    }

    return z;
}

// Individual ZIP file information
struct Entry {

    View name;

    U packed;
    U original;
    U offset;
    U method;
    U flags;
};

// Parse all ZIP entries
std::vector<Entry> parse(
    View data,
    Index index
) {

    std::vector<Entry> files;

    U p = 0;

    for (U i = 0; i < index.count; i++) {

        if (field(data, p, 4) != 0x02014b50) {

            throw Error("Bad central directory signature");
        }

        U n = field(data, p + 28);
        U x = field(data, p + 30);
        U c = field(data, p + 32);

        if (!n || p + 46 + n + x + c > data.size()) {

            throw Error("Bad entry length");
        }

        Entry e{
            data.substr(p + 46, n),
            field(data, p + 20, 4),
            field(data, p + 24, 4),
            field(data, p + 42, 4),
            field(data, p + 10),
            field(data, p + 8)
        };

        U disk = field(data, p + 34);

        View extras = data.substr(p + 46 + n, x);

        if (e.original == 0xffffffff ||
            e.packed == 0xffffffff ||
            e.offset == 0xffffffff ||
            disk == 65535) {

            bool found = false;

            while (extras.size() >= 4) {

                U id = field(extras, 0);
                U size = field(extras, 2);

                if (size > extras.size() - 4) {

                    throw Error("Invalid ZIP extra field");
                }

                if (id == 1) {

                    View info = extras.substr(4, size);

                    U cursor = 0;

                    for (U* v : {
                        &e.original,
                        &e.packed,
                        &e.offset
                    }) {

                        if (*v == 0xffffffff) {

                            *v = field(info, cursor, 8);

                            cursor += 8;
                        }
                    }

                    if (disk == 65535) {

                        disk = field(info, cursor, 4);
                    }

                    found = true;

                    break;
                }

                extras.remove_prefix(4 + size);
            }

            if (!found) {

                throw Error("Missing ZIP64 entry sizes");
            }
        }

        if (disk ||
            e.offset >= index.offset ||
            e.packed > index.offset - e.offset) {

            throw Error(
                "Invalid entry offset or split archive"
            );
        }

        files.push_back(e);

        p += 46 + n + x + c;
    }

    if (p != data.size()) {

        throw Error("Unexpected directory trailer");
    }

    return files;
}

}

// Main ZIP exploration function
void explore(
    const std::string& url,
    const std::string& prefix
) {

    Remote remote(url);

    Index index = locate(remote);

    auto data = remote.read(
        index.offset,
        index.bytes
    );

    auto entries = parse(data, index);

    std::cout << "Archive size: "
              << remote.total
              << " bytes\n";

    std::cout << "Range payload: "
              << remote.transferred
              << " bytes\n";

    std::cout << "Entries: "
              << entries.size()
              << "\n\n";

    std::cout << "      Packed      Original  Path\n";

    U shown = 0;

    for (const auto& e : entries) {

        if (!e.name.starts_with(prefix)) {

            continue;
        }

        std::cout << std::setw(12)
                  << e.packed
                  << std::setw(14)
                  << e.original
                  << "  ";

        for (unsigned char ch : e.name) {

            std::cout << char(
                ch < 32 || ch == 127 ? '?' : ch
            );
        }

        if (e.flags & 1) {

            std::cout << " [encrypted]";
        }

        if (e.method != 0 && e.method != 8) {

            std::cout << " [method "
                      << e.method
                      << "]";
        }

        std::cout << '\n';

        ++shown;
    }

    if (remote.total > 0) {

        double savings =
            (1.0 -
            static_cast<double>(remote.transferred) /
            static_cast<double>(remote.total)) * 100.0;

        std::cout << "\nPayload savings: "
                  << std::fixed
                  << std::setprecision(2)
                  << savings
                  << "%\n";
    }

    std::cout << "\nShown: "
              << shown
              << " of "
              << entries.size()
              << "\n";
}

}
#include <zlib.h>
#include <cstdlib>
#include <filesystem>
#include <fstream>

namespace bytefetch {

namespace {

namespace fs = std::filesystem;

// Validate extraction paths
void checkPath(View name) {

    if (name.empty() ||
        name.front() == '/' ||
        name.find_first_of("\\:") != View::npos ||
        name.find("//") != View::npos ||
        std::count(name.begin(), name.end(), '/') > 64) {

        throw Error("Unsafe ZIP path");
    }

    for (unsigned char ch : name) {

        if (ch < 32 || ch == 127) {

            throw Error("Invalid filename");
        }
    }

    for (const auto& part : fs::path(name)) {

        if (part == ".." || part == ".") {

            throw Error("Unsafe ZIP path");
        }
    }
}

// Decompression engine
struct Inflater {

    z_stream stream{};

    Inflater() {

        if (inflateInit2(&stream, -MAX_WBITS) != Z_OK) {

            throw Error("Cannot initialize decompression");
        }
    }

    ~Inflater() {

        inflateEnd(&stream);
    }
};

// Download and extract an individual file
void saveEntry(
    Remote& remote,
    const Entry& e,
    U expectedCRC,
    U directoryStart,
    const fs::path& path
) {

    if (e.flags & 1) {

        throw Error("Encrypted files are unsupported");
    }

    if (e.method != 0 && e.method != 8) {

        throw Error("Only Store and Deflate are supported");
    }

    // Read local ZIP header
    auto local = remote.read(e.offset, 30);

    U nameSize = field(local, 26);
    U extraSize = field(local, 28);

    U headerSize = 30 + nameSize + extraSize;

    if (field(local, 0, 4) != 0x04034b50 ||
        field(local, 8) != e.method ||
        field(local, 6) != e.flags ||
        nameSize != e.name.size() ||
        headerSize > directoryStart - e.offset ||
        e.packed > directoryStart - e.offset - headerSize) {

        throw Error("Invalid local ZIP header");
    }

    if (remote.read(e.offset + 30, nameSize) != e.name) {

        throw Error("ZIP filename mismatch");
    }

    // Create destination directories
    fs::create_directories(path.parent_path());

    if (fs::exists(path)) {

        throw Error("Duplicate ZIP path");
    }

    // Open output file
    std::ofstream out;

    out.exceptions(
        std::ios::badbit |
        std::ios::failbit
    );

    out.open(path, std::ios::binary);

    U written = 0;

    uLong crc = crc32(0, Z_NULL, 0);

    // Write and verify extracted data
    auto emit = [&](const Bytef* buffer, unsigned length) {

        if (length > e.original - written) {

            throw Error("Output exceeds declared size");
        }

        out.write(
            reinterpret_cast<const char*>(buffer),
            length
        );

        crc = crc32(crc, buffer, length);

        written += length;
    };

    Inflater inflater;

    auto& s = inflater.stream;

    Bytef output[65536];

    bool ended = false;

    U consumed = 0;

    // Download compressed content in 4 MiB chunks
    while (consumed < e.packed) {

        U n = std::min<U>(
            4ULL << 20,
            e.packed - consumed
        );

        auto chunk = remote.read(
            e.offset + headerSize + consumed,
            n
        );

        consumed += n;

        auto bytes = reinterpret_cast<Bytef*>(
            chunk.data()
        );

        // Uncompressed ZIP entries
        if (e.method == 0) {

            emit(bytes, static_cast<unsigned>(n));

            continue;
        }

        // Deflate compressed entries
        s.next_in = bytes;

        s.avail_in = static_cast<uInt>(n);

        do {

            s.next_out = output;

            s.avail_out = sizeof(output);

            int result = inflate(&s, Z_NO_FLUSH);

            unsigned produced =
                sizeof(output) - s.avail_out;

            if (produced) {

                emit(output, produced);
            }

            if (result == Z_STREAM_END) {

                if (s.avail_in || consumed != e.packed) {

                    throw Error(
                        "Unexpected trailing compressed data"
                    );
                }

                ended = true;

                break;
            }

            if (result == Z_BUF_ERROR && !s.avail_in) {

                break;
            }

            if (result != Z_OK) {

                throw Error("Invalid Deflate stream");
            }

        } while (s.avail_in || !s.avail_out);
    }

    out.close();

    // CRC32 and file size verification
    if ((e.method == 8 && !ended) ||
        written != e.original ||
        crc != expectedCRC) {

        throw Error(
            "File size or CRC32 verification failed"
        );
    }
}

} // namespace

// Main selective extraction function
void extract(
    const std::string& url,
    const std::string& target,
    bool isFolder
) {

    checkPath(target);

    std::string key = target;

    if (isFolder && !key.ends_with('/')) {

        key += '/';
    }

    std::cout << "\nConnecting to remote archive...\n";

    Remote remote(url);

    auto index = locate(remote);

    auto data = remote.read(
        index.offset,
        index.bytes
    );

    auto entries = parse(data, index);

    struct Item {

        Entry entry;

        U crc;
    };

    std::vector<Item> selected;

    U cursor = 0;
    U total = 0;

    // Initial extraction safety limit: 2 GiB
    constexpr U maxOutput = 2ULL << 30;

    // Find selected files
    for (const auto& e : entries) {

        U crc = field(data, cursor + 16, 4);

        cursor += 46 +
                  e.name.size() +
                  field(data, cursor + 30) +
                  field(data, cursor + 32);

        if (isFolder
                ? !e.name.starts_with(key)
                : e.name != key) {

            continue;
        }

        checkPath(e.name);

        if (selected.size() >= 10000 ||
            e.original > maxOutput - total) {

            throw Error(
                "Selection exceeds 10000 entries or 2 GiB"
            );
        }

        total += e.original;

        selected.push_back({e, crc});
    }

    if (selected.empty()) {

        throw Error("No matching ZIP entry");
    }

    std::cout << "Selected entries: "
              << selected.size()
              << "\n";

    std::cout << "Starting selective download...\n\n";

    fs::create_directories("downloads");

    if (fs::is_symlink("downloads")) {

        throw Error("Use a local downloads folder");
    }

    if (fs::space("downloads").available < total) {

        throw Error("Insufficient disk space");
    }

    // Create a unique destination directory
    char folder[] = "downloads/ByteFetch-XXXXXX";

    if (!mkdtemp(folder)) {

        throw Error("Cannot create output folder");
    }

    U count = 0;

    try {

        for (const auto& item : selected) {

            const auto& e = item.entry;

            auto path =
                fs::path(folder) / fs::path(e.name);

            // Preserve original folder structure
            if (e.name.ends_with('/')) {

                fs::create_directories(path);

                continue;
            }

            saveEntry(
                remote,
                e,
                item.crc,
                index.offset,
                path
            );

            ++count;

            std::cout << "[CRC OK] "
                      << e.name
                      << '\n';
        }

    } catch (...) {

        // Remove incomplete extraction
        std::error_code ec;

        fs::remove_all(folder, ec);

        if (ec) {

            std::cerr << "Incomplete output in "
                      << folder
                      << '\n';
        }

        throw;
    }

    // Display download statistics
    std::cout << "\n========================================\n";

    std::cout << "       EXTRACTION COMPLETED\n";

    std::cout << "========================================\n";

    std::cout << "Files downloaded: "
              << count
              << '\n';

    std::cout << "Saved in: "
              << folder
              << '\n';

    std::cout << "Original archive size: "
              << remote.total
              << " bytes\n";

    std::cout << "Actual payload downloaded: "
              << remote.transferred
              << " bytes\n";

    std::cout << "Extracted size: "
              << total
              << " bytes\n";

    double savings =
        100.0 * (
            1.0 -
            static_cast<double>(remote.transferred) /
            static_cast<double>(remote.total)
        );

    std::cout << "Payload savings: "
              << std::fixed
              << std::setprecision(2)
              << savings
              << "%\n";

    std::cout << "========================================\n";
}

}