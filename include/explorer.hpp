#pragma once

#include <string>

namespace bytefetch {

    // Explore remote ZIP archive
    void explore(
        const std::string& url,
        const std::string& prefix
    );

    // Download selected files or folders
    void extract(
        const std::string& url,
        const std::string& target,
        bool isFolder
    );

}