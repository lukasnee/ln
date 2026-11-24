// Copyright (c) 2026 Lukas Neverauskis <lukas.neverauskis@gmail.com>
// SPDX-License-Identifier: GPL-2.0-only

#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>
#include <system_error>

namespace ln {

/**
 * @brief Byte source modeled after POSIX read(). Unlike POSIX, errors are
 * std::errc values rather than -1 and errno. There is no non-blocking mode.
 */
class ReadStream {
public:
    virtual ~ReadStream() = default;

    /**
     * @brief Read up to buf.size() bytes, blocking until at least one is
     * available.
     *
     * @param buf empty returns 0.
     * @return number of bytes read. 0 for a non-empty buf means end of stream.
     * @return std::errc on failure. Values match the errno constants.
     */
    [[nodiscard]] virtual std::expected<std::size_t, std::errc> read(
        std::span<std::uint8_t> buf) = 0;
};

} // namespace ln
