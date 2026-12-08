#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>

namespace minipdf {

// The bytes of a file, memory-mapped when possible so that opening a large
// document does not copy it.
class FileData {
public:
    // Returns null and fills `error` when the file cannot be read.
    static std::shared_ptr<FileData> open(const std::string& path, std::string* error);
    static std::shared_ptr<FileData> fromBytes(std::string bytes);

    ~FileData();
    FileData(const FileData&) = delete;
    FileData& operator=(const FileData&) = delete;

    const uint8_t* data() const { return data_; }
    size_t size() const { return size_; }

private:
    FileData() = default;

    const uint8_t* data_ = nullptr;
    size_t size_ = 0;
    bool mapped_ = false;
    std::string owned_;
};

}  // namespace minipdf
