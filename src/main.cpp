#include "queue.hpp"
#include "http.hpp"
#include "explorer.hpp"
#include "github.hpp"

#include <curl/curl.h>
#include <zlib.h>
#include <iostream>
#include <stdexcept>
#include <string>

#include <unistd.h>
#include <vector>

int main(int argc, char** argv) {

    if (
        argc > 1 &&
        (
            std::string(argv[1]) == "remove-bg" ||
            std::string(argv[1]) == "compress"
        )
    ) {

        char py[] =
            MEDIA_ROOT "/.media/bin/python";

        char script[] =
            MEDIA_ROOT "/media/tools.py";

        std::vector<char*> args {
            py,
            script
        };

        args.insert(
            args.end(),
            argv + 1,
            argv + argc
        );

        args.push_back(nullptr);

        execv(py, args.data());

        std::cerr
            << "Media environment missing."
            << std::endl;

        return 1;
    }


    if (curl_global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK) {
        return 1;
    }

    int status = 0;

    try {

        std::string cmd =
            argc > 1 ? argv[1] : "--help";

        // Display commands
        if (cmd == "--help" || cmd == "-h") {

            std::cout
                << "ByteFetch 0.9 | libcurl "
                << curl_version_info(CURLVERSION_NOW)->version
                << " | zlib "
                << zlibVersion()
                << "\n\n"

                << "bytefetch remove-bg PHOTO\nbytefetch compress FILE 200KB\nbytefetch queue add URL FILENAME\n"
                << "bytefetch queue list\n"
                << "bytefetch queue run [KiB/s]\nbytefetch queue priority ID high|medium|low\n"
                << "bytefetch queue pause ID\n"
                << "bytefetch queue resume ID\n"
                << "bytefetch queue cancel ID\n"
                << "bytefetch probe URL\n"

                << "bytefetch download URL [filename]\n"

                << "bytefetch explore URL [prefix]\n"

                << "bytefetch extract URL --file PATH\n"

                << "bytefetch extract URL --folder PATH\n"

                << "bytefetch github list REPO [PATH] [BRANCH]\n"

                << "bytefetch github file REPO PATH [BRANCH]\n"

                << "bytefetch github folder REPO PATH [BRANCH]\n";
        }

        else if (cmd == "queue") {

            bytefetch::queueCommand(argc, argv);
        }

        // HTTP Range detection
        else if (cmd == "probe" && argc == 3) {

            bytefetch::probe(argv[2]);
        }

        // Direct file downloading
        else if (
            cmd == "download" &&
            (argc == 3 || argc == 4)
        ) {

            bytefetch::download(
                argv[2],
                argc == 4 ? argv[3] : ""
            );
        }

        // ZIP exploration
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

            std::string option = argv[3];

            if (option != "--file" &&
                option != "--folder") {

                throw std::runtime_error(
                    "Use --file or --folder"
                );
            }

            bytefetch::extract(
                argv[2],
                argv[4],
                option == "--folder"
            );
        }

        // GitHub functionality
        else if (
            cmd == "github" &&
            argc >= 4 &&
            argc <= 6
        ) {

            std::string action = argv[2];
            std::string url = argv[3];

            std::string path =
                argc >= 5 ? argv[4] : "";

            std::string branch =
                argc == 6 ? argv[5] : "";

            // Explore GitHub repository
            if (action == "list") {

                bytefetch::githubExplore(
                    url,
                    branch,
                    path
                );
            }

            // Download individual GitHub file
            else if (action == "file") {

                bytefetch::githubDownloadFile(
                    url,
                    branch,
                    path
                );
            }

            // Download complete GitHub folder
            else if (action == "folder") {

                bytefetch::githubDownloadFolder(
                    url,
                    branch,
                    path
                );
            }

            else {

                throw std::runtime_error(
                    "Use list, file or folder"
                );
            }
        }

        else {

            throw std::runtime_error(
                "Invalid arguments. Run bytefetch --help"
            );
        }

    } catch (const std::exception& e) {

        std::cerr << "ByteFetch error: "
                  << e.what()
                  << '\n';

        status = 1;
    }

    curl_global_cleanup();

    return status;
}