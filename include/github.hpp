#pragma once

#include <string>

namespace bytefetch {

void githubExplore(
    const std::string& url,
    const std::string& branch = "",
    const std::string& path = ""
);

void githubDownloadFile(
    const std::string& url,
    const std::string& branch,
    const std::string& path
);

void githubDownloadFolder(
    const std::string& url,
    const std::string& branch,
    const std::string& path
);

}