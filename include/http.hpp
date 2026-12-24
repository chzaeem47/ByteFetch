#pragma once

#include <string>

namespace bytefetch {

    void probe(const std::string& url);

    void download(
        const std::string& url,
        const std::string& filename
    );
}