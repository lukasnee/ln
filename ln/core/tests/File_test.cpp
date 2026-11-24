// Copyright (c) 2026 Lukas Neverauskis <lukas.neverauskis@gmail.com>
// SPDX-License-Identifier: GPL-2.0-only

#include "ln/File.hpp"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cerrno>
#include <string>

namespace {

class FakeStream : public ln::ReadStream, public ln::WriteStream {
public:
    std::string input;
    std::string output;
    std::size_t max_write_chunk = std::string::npos;
    std::errc read_error{};

    std::expected<std::size_t, std::errc> read(
        std::span<std::uint8_t> buf) override {
        if (this->read_error != std::errc{}) {
            return std::unexpected(this->read_error);
        }
        const std::size_t n = std::min(buf.size(), this->input.size());
        std::copy_n(this->input.begin(), n, buf.begin());
        this->input.erase(0, n);
        return n;
    }

    std::expected<std::size_t, std::errc> write(
        std::span<const std::uint8_t> buf) override {
        const std::size_t n = std::min(buf.size(), this->max_write_chunk);
        const auto part = buf.first(n);
        this->output.append(part.begin(), part.end());
        return n;
    }
};

} // namespace

TEST_CASE("ln::File writes to a WriteStream", "[ln::File]") {
    FakeStream stream;
    ln::File file(nullptr, &stream);

    REQUIRE(std::fputs("hello", file.c_file()) >= 0);
    REQUIRE(std::fflush(file.c_file()) == 0);

    REQUIRE(stream.output == "hello");
}

TEST_CASE("ln::File loops over short writes", "[ln::File]") {
    FakeStream stream;
    stream.max_write_chunk = 2;
    ln::File file(nullptr, &stream);

    REQUIRE(std::fputs("hello", file.c_file()) >= 0);
    REQUIRE(std::fflush(file.c_file()) == 0);

    REQUIRE(stream.output == "hello");
}

TEST_CASE("ln::File reads from a ReadStream until end of stream",
          "[ln::File]") {
    FakeStream stream;
    stream.input = "abc";
    ln::File file(&stream, nullptr);

    REQUIRE(std::fgetc(file.c_file()) == 'a');
    REQUIRE(std::fgetc(file.c_file()) == 'b');
    REQUIRE(std::fgetc(file.c_file()) == 'c');
    REQUIRE(std::fgetc(file.c_file()) == EOF);
    REQUIRE(std::feof(file.c_file()) != 0);
}

TEST_CASE("ln::File reports a ReadStream error as errno", "[ln::File]") {
    FakeStream stream;
    stream.read_error = std::errc::io_error;
    ln::File file(&stream, nullptr);

    errno = 0;
    REQUIRE(std::fgetc(file.c_file()) == EOF);
    REQUIRE(std::ferror(file.c_file()) != 0);
    REQUIRE(errno == EIO);
}

TEST_CASE("ln::File copies share the stream FILE", "[ln::File]") {
    FakeStream stream;
    ln::File file(nullptr, &stream);
    {
        const ln::File copy = file;
        REQUIRE(std::fputs("hi", file.c_file()) >= 0);
    }
    REQUIRE(std::fflush(file.c_file()) == 0);

    REQUIRE(stream.output == "hi");
}
