// Copyright (c) 2026 Lukas Neverauskis <lukas.neverauskis@gmail.com>
// SPDX-License-Identifier: GPL-2.0-only

#pragma once

#include "ln/ln.h"
#include "ln/ReadStream.hpp"
#include "ln/WriteStream.hpp"

#include <cstdio>
#include <memory>
#include <span>

namespace ln {

/**
 * @brief Shared-ownership RAII handle to a C FILE* backed by a standard
 * stream, filesystem file, memory buffer or ln stream. Copies share one FILE*,
 * which is closed when the last copy is destroyed.
 */
class File {
public:
    File() = delete;

    /**
     * @brief Construct for standard files: stdin, stdout, stderr.
     */
    explicit File(FILE *file);

    /**
     * @brief Construct for regular files on filesystem.
     */
    explicit File(const char *path, const char *mode);

    /**
     * @brief Construct for memory files.
     */
    explicit File(std::span<char> mem_data, const char *mode);

    /**
     * @brief Construct for streams. The streams must outlive all copies of this
     * File.
     *
     * @param read_stream nullptr for a write-only file.
     * @param write_stream nullptr for a read-only file.
     */
    explicit File(ReadStream *read_stream, WriteStream *write_stream);

    FILE *c_file();

    ~File();

private:
    static void file_deleter(FILE *f);

    std::shared_ptr<FILE> file;
};

} // namespace ln
