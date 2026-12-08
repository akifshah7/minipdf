#include "base/file.h"

#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

namespace minipdf {

std::shared_ptr<FileData> FileData::open(const std::string& path, std::string* error) {
    auto fail = [&](const std::string& why) {
        if (error) *error = why;
        return std::shared_ptr<FileData>();
    };

    int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) return fail(std::strerror(errno));

    struct stat st {};
    if (fstat(fd, &st) != 0) {
        std::string why = std::strerror(errno);
        ::close(fd);
        return fail(why);
    }
    if (!S_ISREG(st.st_mode)) {
        ::close(fd);
        return fail("not a regular file");
    }
    if (st.st_size == 0) {
        ::close(fd);
        return fail("the file is empty");
    }

    std::shared_ptr<FileData> file(new FileData());
    const size_t size = static_cast<size_t>(st.st_size);
    void* map = mmap(nullptr, size, PROT_READ, MAP_PRIVATE, fd, 0);
    if (map != MAP_FAILED) {
        file->data_ = static_cast<const uint8_t*>(map);
        file->size_ = size;
        file->mapped_ = true;
        ::close(fd);
        return file;
    }

    file->owned_.resize(size);
    size_t done = 0;
    while (done < size) {
        ssize_t n = ::read(fd, file->owned_.data() + done, size - done);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) break;
        done += static_cast<size_t>(n);
    }
    ::close(fd);
    if (done != size) return fail("could not read the whole file");
    file->data_ = reinterpret_cast<const uint8_t*>(file->owned_.data());
    file->size_ = size;
    return file;
}

std::shared_ptr<FileData> FileData::fromBytes(std::string bytes) {
    std::shared_ptr<FileData> file(new FileData());
    file->owned_ = std::move(bytes);
    file->data_ = reinterpret_cast<const uint8_t*>(file->owned_.data());
    file->size_ = file->owned_.size();
    return file;
}

FileData::~FileData() {
    if (mapped_) munmap(const_cast<uint8_t*>(data_), size_);
}

}  // namespace minipdf
