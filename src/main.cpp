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

            std::cout << "\nVersion: 0.4\n";

            std::cout << "libcurl: "
                      << curl_version_info(CURLVERSION_NOW)->version
                      << '\n';

            std::cout << "zlib: "
                      << zlibVersion()
                      << "\n\n";

            std::cout << "Available Commands:\n\n";

            std::cout << "  bytefetch probe URL\n\n";

            std::cout << "  bytefetch download URL [filename]\n\n";

            std::cout << "  bytefetch explore URL [folder-prefix]\n\n";

            std::cout << "  bytefetch extract URL --file FILE_PATH\n\n";

            std::cout << "  bytefetch extract URL --folder FOLDER_PATH\n\n";
        }

        // Check HTTP Range support
        else if (cmd == "probe" && argc == 3) {

            bytefetch::probe(argv[2]);
        }

        // Download complete file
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

        // Selective ZIP extraction
        else if (cmd == "extract" && argc == 5) {

            std::string url = argv[2];
            std::string option = argv[3];
            std::string target = argv[4];

            // Download individual file
            if (option == "--file") {

                bytefetch::extract(
                    url,
                    target,
                    false
                );
            }

            // Download complete folder
            else if (option == "--folder") {

                bytefetch::extract(
                    url,
                    target,
                    true
                );
            }

            else {

                std::cerr
                    << "Invalid option. Use --file or --folder\n";

                status = 2;
            }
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