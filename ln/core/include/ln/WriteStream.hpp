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
 * @brief Byte sink modeled after POSIX write(). Unlike POSIX, errors are
 * std::errc values rather than -1 and errno. There is no non-blocking mode. A
 * failure reports no partial count.
 */
class WriteStream {
public:
    virtual ~WriteStream() = default;

    /**
     * @brief Write up to buf.size() bytes, blocking until at least one is
     * accepted. The count may be less than buf.size(), so callers may need to
     * loop until all data is written.
     *
     * @param buf empty returns 0.
     * @return number of bytes written.
     * @return std::errc on failure. Values match the errno constants.
     */
    [[nodiscard]] virtual std::expected<std::size_t, std::errc> write(
        std::span<const std::uint8_t> buf) = 0;
};

} // namespace ln
