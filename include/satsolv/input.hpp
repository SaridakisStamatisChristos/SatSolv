#pragma once
#include <filesystem>
#include <memory>
namespace satsolv {
// Private directory created atomically, cleaned on every exit path.
class TemporaryDirectory {
    std::filesystem::path path_;
public:
    TemporaryDirectory();
    ~TemporaryDirectory();
    TemporaryDirectory(const TemporaryDirectory&)=delete;
    TemporaryDirectory& operator=(const TemporaryDirectory&)=delete;
    const std::filesystem::path& path() const noexcept{return path_;}
};
class PreparedInput {
    std::unique_ptr<TemporaryDirectory> temporary_;
    std::filesystem::path path_;
public:
    explicit PreparedInput(const std::filesystem::path&);
    const std::filesystem::path& path() const noexcept{return path_;}
};
} // namespace satsolv
