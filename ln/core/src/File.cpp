// Copyright (c) 2026 Lukas Neverauskis <lukas.neverauskis@gmail.com>
// SPDX-License-Identifier: GPL-2.0-only

#ifndef _GNU_SOURCE
#define _GNU_SOURCE // for fopencookie(), must precede the first libc header
#endif

#include "ln/File.hpp"

#include <cerrno>
#include <cstdint>
#include <new>

namespace ln {

namespace {

struct StreamCookie {
    ReadStream *read_stream;
    WriteStream *write_stream;
};

ssize_t cookie_read(void *cookie, char *buf, size_t size) {
    if (size == 0) {
        return 0;
    }
    auto &self = *static_cast<StreamCookie *>(cookie);
    const auto got =
        self.read_stream->read({reinterpret_cast<std::uint8_t *>(buf), size});
    if (!got) {
        errno = static_cast<int>(got.error());
        return -1;
    }
    return static_cast<ssize_t>(*got);
}

ssize_t cookie_write(void *cookie, const char *buf, size_t size) {
    if (size == 0) {
        return 0;
    }
    auto &self = *static_cast<StreamCookie *>(cookie);
    // glibc treats a short cookie write as an error, so loop here.
    size_t done = 0;
    while (done < size) {
        const auto rc = self.write_stream->write(
            {reinterpret_cast<const std::uint8_t *>(buf) + done, size - done});
        if (!rc) {
            errno = static_cast<int>(rc.error());
            return -1;
        }
        if (*rc == 0) {
            errno = EIO;
            return -1;
        }
        done += *rc;
    }
    return static_cast<ssize_t>(done);
}

int cookie_close(void *cookie) {
    delete static_cast<StreamCookie *>(cookie);
    return 0;
}

FILE *open_stream(ReadStream *read_stream, WriteStream *write_stream) {
    if (!read_stream && !write_stream) {
        return nullptr;
    }
    auto *cookie = new (std::nothrow) StreamCookie{read_stream, write_stream};
    if (!cookie) {
        return nullptr;
    }
    cookie_io_functions_t funcs{};
    if (read_stream) {
        funcs.read = cookie_read;
    }
    if (write_stream) {
        funcs.write = cookie_write;
    }
    funcs.close = cookie_close;
    const char *mode = "w";
    if (read_stream) {
        mode = write_stream ? "r+" : "r";
    }
    FILE *file = fopencookie(cookie, mode, funcs);
    if (!file) {
        delete cookie;
    }
    return file;
}

} // namespace

File::File(FILE *file) : file{file, file_deleter} {
    if (!file) {
        LN_PANIC();
    }
    if (file != stdout && file != stdin && file != stderr) {
        LN_PANIC();
    }
}

File::File(const char *path, const char *mode)
    : file{fopen(path, mode), file_deleter} {
    if (!this->file) {
        LN_PANIC();
    }
}

File::File(std::span<char> mem_data, const char *mode)
    : file{fmemopen(mem_data.data(), mem_data.size(), mode), file_deleter} {
    if (!this->file) {
        LN_PANIC();
    }
}

File::File(ReadStream *read_stream, WriteStream *write_stream)
    : file{open_stream(read_stream, write_stream), file_deleter} {
    if (!this->file) {
        LN_PANIC();
    }
}

FILE *File::c_file() { return this->file.get(); }

File::~File() = default;

void File::file_deleter(FILE *f) {
    if (f && f != stdin && f != stdout && f != stderr) {
        fclose(f); // NOLINT
    }
}

} // namespace ln
