#include "http.hpp"
#include "explorer.hpp"

#include <curl/curl.h>
#include <zlib.h>
#include <iostream>
#include <string>
#include <exception>

int main(int argc, char** argv) {

    if (curl_global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK) {

        std::cerr << "Cannot initialize libcurl\n";
        return 1;
    }

    int status = 0;

    try {

        const std::string cmd =
            argc > 1 ? argv[1] : "--help";

        // Display available commands
        if (cmd == "--help" || cmd == "-h") {

            std::cout << "\n";
            std::cout << "========================================\n";
            std::cout << "              BYTEFETCH                 \n";
            std::cout << "       Intelligent Download Manager     \n";
            std::cout << "========================================\n";

            std::cout << "\nVersion: 0.3\n";

            std::cout << "libcurl: "
                      << curl_version_info(CURLVERSION_NOW)->version
                      << '\n';

            std::cout << "zlib: "
                      << zlibVersion()
                      << "\n\n";

            std::cout << "Available Commands:\n\n";

            std::cout << "  bytefetch probe URL\n";

            std::cout << "  bytefetch download URL [filename]\n";

            std::cout << "  bytefetch explore URL [folder-prefix]\n";

            std::cout << "\n";
        }

        // Check HTTP Range support
        else if (cmd == "probe" && argc == 3) {

            bytefetch::probe(argv[2]);
        }

        // Download complete files
        else if (
            cmd == "download" &&
            (argc == 3 || argc == 4)
        ) {

            bytefetch::download(
                argv[2],
                argc == 4 ? argv[3] : ""
            );
        }

        // Explore remote ZIP archive
        else if (
            cmd == "explore" &&
            (argc == 3 || argc == 4)
        ) {

            bytefetch::explore(
                argv[2],
                argc == 4 ? argv[3] : ""
            );
        }

        // Invalid command
        else {

            std::cerr
                << "Invalid arguments. Run bytefetch --help\n";

            status = 2;
        }

    } catch (const std::exception& e) {

        std::cerr << "\nByteFetch Error: "
                  << e.what()
                  << '\n';

        status = 1;
    }

    curl_global_cleanup();

    return status;
}