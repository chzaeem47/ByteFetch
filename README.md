# ByteFetch

An open-source intelligent download manager
built for Linux using C++20.

## Planned Features

- Selective ZIP downloading
- GitHub folder downloading
- Intelligent download management
- Priority-based bandwidth scheduling
- Target-size file compression

## Technology Stack

- C++20
- Ubuntu Linux
- CMake
- libcurl
- zlib
- SQLite
- React

## Team

- Zaeem Ahmad — FA24-BCS-240
- Arslan Ahmad — FA24-BCS-238
- Ali Imran — FA24-BCS-228

## Build

    cmake -S . -B build
    cmake --build build --parallel 4
    ./build/bytefetch