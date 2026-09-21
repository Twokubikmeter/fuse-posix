#include <cstdlib>
#include <filesystem>
#include <optional>
#include <sstream>
#include <string>

std::optional<std::filesystem::path> findRucio()
{
    const std::string name = "rucio";
    namespace fs = std::filesystem;

    const char* pathEnv = std::getenv("PATH");
    if (!pathEnv)
        return std::nullopt;

#ifdef _WIN32
    constexpr char separator = ';';
#else
    constexpr char separator = ':';
#endif

    std::stringstream paths(pathEnv);
    std::string directory;

    while (std::getline(paths, directory, separator)) {
        fs::path candidate = fs::path(directory) / name;

#ifdef _WIN32
        // Windows executables may omit the .exe extension.
        if (!candidate.has_extension()) {
            fs::path exeCandidate = candidate;
            exeCandidate += ".exe";

            if (fs::exists(exeCandidate) &&
                fs::is_regular_file(exeCandidate)) {
                return fs::absolute(exeCandidate);
            }
        }
#endif

        if (fs::exists(candidate) && fs::is_regular_file(candidate)) {
#ifndef _WIN32
            // On POSIX, check that at least one execute bit is set.
            auto perms = fs::status(candidate).permissions();
            using P = fs::perms;

            if ((perms & (P::owner_exec | P::group_exec | P::others_exec))
                == P::none) {
                continue;
            }
#endif
            return fs::absolute(candidate);
        }
    }

    return std::nullopt;
}