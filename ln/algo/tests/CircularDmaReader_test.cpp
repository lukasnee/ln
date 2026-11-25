// Copyright (c) 2026 Lukas Neverauskis <lukas.neverauskis@gmail.com>
// SPDX-License-Identifier: GPL-2.0-only

#include "ln/algo/CircularDmaReader.hpp"

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <initializer_list>

namespace {

// Stands in for circular DMA: writes bytes and reports the head like hardware.
struct Producer {
    explicit Producer(std::span<std::uint8_t> buffer) : buffer(buffer) {}

    std::size_t push(std::initializer_list<std::uint8_t> bytes) {
        for (const auto byte : bytes) {
            this->buffer[this->head] = byte;
            this->head = (this->head + 1) % this->buffer.size();
        }
        return this->head;
    }

    std::span<std::uint8_t> buffer;
    std::size_t head = 0;
};

} // namespace

TEST_CASE("init rejects non power of two size",
          "[ln::algo::CircularDmaReader]") {
    std::array<std::uint8_t, 6> storage{};
    ln::algo::CircularDmaReader ring;
    REQUIRE_FALSE(ring.init(storage));
}

TEST_CASE("init rejects a second call", "[ln::algo::CircularDmaReader]") {
    std::array<std::uint8_t, 8> storage{};
    std::array<std::uint8_t, 4> other{};
    ln::algo::CircularDmaReader ring;
    REQUIRE(ring.init(storage));
    REQUIRE_FALSE(ring.init(other));
    REQUIRE(ring.get_buf().data() == storage.data());
}

TEST_CASE("read returns bytes in order", "[ln::algo::CircularDmaReader]") {
    std::array<std::uint8_t, 8> storage{};
    ln::algo::CircularDmaReader ring;
    REQUIRE(ring.init(storage));
    Producer producer{storage};

    REQUIRE(ring.get_available(producer.head) == 0);
    ring.producer_update_head(producer.push({1, 2, 3}));
    REQUIRE(ring.get_available(producer.head) == 3);

    std::array<std::uint8_t, 4> out{};
    REQUIRE(ring.read(producer.head, out.data(), out.size()) == 3);
    REQUIRE(out[0] == 1);
    REQUIRE(out[1] == 2);
    REQUIRE(out[2] == 3);
    REQUIRE(ring.get_available(producer.head) == 0);
}

TEST_CASE("get_available follows live head without an event",
          "[ln::algo::CircularDmaReader]") {
    std::array<std::uint8_t, 8> storage{};
    ln::algo::CircularDmaReader ring;
    REQUIRE(ring.init(storage));
    Producer producer{storage};

    producer.push({1, 2});
    REQUIRE(ring.get_available(producer.head) == 2);
}

TEST_CASE("read max limits the copy", "[ln::algo::CircularDmaReader]") {
    std::array<std::uint8_t, 8> storage{};
    ln::algo::CircularDmaReader ring;
    REQUIRE(ring.init(storage));
    Producer producer{storage};
    ring.producer_update_head(producer.push({1, 2, 3}));

    std::array<std::uint8_t, 2> out{};
    REQUIRE(ring.read(producer.head, out.data(), out.size()) == 2);
    REQUIRE(ring.get_available(producer.head) == 1);
    REQUIRE(ring.read(producer.head, out.data(), out.size()) == 1);
    REQUIRE(out[0] == 3);
}

TEST_CASE("read handles wrap around", "[ln::algo::CircularDmaReader]") {
    std::array<std::uint8_t, 4> storage{};
    ln::algo::CircularDmaReader ring;
    REQUIRE(ring.init(storage));
    Producer producer{storage};
    std::array<std::uint8_t, 4> out{};

    ring.producer_update_head(producer.push({1, 2, 3}));
    REQUIRE(ring.read(producer.head, out.data(), out.size()) == 3);

    ring.producer_update_head(producer.push({4, 5, 6}));
    REQUIRE(ring.read(producer.head, out.data(), out.size()) == 3);
    REQUIRE(out[0] == 4);
    REQUIRE(out[1] == 5);
    REQUIRE(out[2] == 6);
}

TEST_CASE("overrun drops unread data", "[ln::algo::CircularDmaReader]") {
    std::array<std::uint8_t, 4> storage{};
    ln::algo::CircularDmaReader ring;
    REQUIRE(ring.init(storage));
    Producer producer{storage};

    ring.producer_update_head(producer.push({1, 2, 3}));
    ring.producer_update_head(producer.push({4, 5}));
    REQUIRE(ring.get_stats().overruns == 1);
    REQUIRE(ring.get_available(producer.head) == 0);

    producer.push({6, 7});
    std::array<std::uint8_t, 4> out{};
    REQUIRE(ring.read(producer.head, out.data(), out.size()) == 2);
    REQUIRE(out[0] == 6);
    REQUIRE(out[1] == 7);
}

TEST_CASE("reset drops unread data and realigns",
          "[ln::algo::CircularDmaReader]") {
    std::array<std::uint8_t, 4> storage{};
    ln::algo::CircularDmaReader ring;
    REQUIRE(ring.init(storage));
    Producer producer{storage};

    ring.producer_update_head(producer.push({1, 2}));
    producer.head = 0;
    ring.producer_reset();
    REQUIRE(ring.get_available(producer.head) == 0);

    ring.producer_update_head(producer.push({7, 8, 9}));
    std::array<std::uint8_t, 4> out{};
    REQUIRE(ring.read(producer.head, out.data(), out.size()) == 3);
    REQUIRE(out[0] == 7);
    REQUIRE(out[1] == 8);
    REQUIRE(out[2] == 9);
}

TEST_CASE("reset realigns when the reader consumed without an event",
          "[ln::algo::CircularDmaReader]") {
    std::array<std::uint8_t, 4> storage{};
    ln::algo::CircularDmaReader ring;
    REQUIRE(ring.init(storage));
    Producer producer{storage};
    std::array<std::uint8_t, 4> out{};

    producer.push({1, 2});
    REQUIRE(ring.read(producer.head, out.data(), out.size()) == 2);
    producer.head = 0;
    ring.producer_reset();
    REQUIRE(ring.get_available(producer.head) == 0);

    ring.producer_update_head(producer.push({7}));
    REQUIRE(ring.read(producer.head, out.data(), out.size()) == 1);
    REQUIRE(out[0] == 7);
}

TEST_CASE("reset right after an overrun realigns the reader",
          "[ln::algo::CircularDmaReader]") {
    std::array<std::uint8_t, 4> storage{};
    ln::algo::CircularDmaReader ring;
    REQUIRE(ring.init(storage));
    Producer producer{storage};
    std::array<std::uint8_t, 4> out{};

    ring.producer_update_head(producer.push({1, 2, 3}));
    ring.producer_update_head(producer.push({4, 5, 6}));
    ring.producer_update_head(producer.push({7, 8}));
    REQUIRE(ring.get_stats().overruns == 1);
    REQUIRE(ring.get_available(producer.head) == 0);
    producer.push({9, 10});
    REQUIRE(ring.read(producer.head, out.data(), out.size()) == 2);
    producer.head = 0;
    ring.producer_reset();
    REQUIRE(ring.get_available(producer.head) == 0);

    ring.producer_update_head(producer.push({11}));
    REQUIRE(ring.read(producer.head, out.data(), out.size()) == 1);
    REQUIRE(out[0] == 11);
}

TEST_CASE("stats count one overrun until the reader catches up",
          "[ln::algo::CircularDmaReader]") {
    std::array<std::uint8_t, 4> storage{};
    ln::algo::CircularDmaReader ring;
    REQUIRE(ring.init(storage));
    Producer producer{storage};
    std::array<std::uint8_t, 4> out{};

    REQUIRE(ring.get_stats().overruns == 0);

    ring.producer_update_head(producer.push({1, 2, 3}));
    ring.producer_update_head(producer.push({4, 5}));
    REQUIRE(ring.get_stats().overruns == 1);
    ring.producer_update_head(producer.push({6}));
    REQUIRE(ring.get_stats().overruns == 1);

    // Reading applies the resync and drops everything produced so far.
    REQUIRE(ring.read(producer.head, out.data(), out.size()) == 0);

    ring.producer_update_head(producer.push({7, 8, 9}));
    REQUIRE(ring.get_stats().overruns == 1);
    REQUIRE(ring.read(producer.head, out.data(), out.size()) == 3);
    REQUIRE(out[0] == 7);
    REQUIRE(out[1] == 8);
    REQUIRE(out[2] == 9);

    // The reader has caught up, so a new lap behind counts again.
    ring.producer_update_head(producer.push({10, 11}));
    REQUIRE(ring.get_stats().overruns == 1);
    ring.producer_update_head(producer.push({12, 13}));
    REQUIRE(ring.get_stats().overruns == 2);
}

TEST_CASE("stats count resets", "[ln::algo::CircularDmaReader]") {
    std::array<std::uint8_t, 4> storage{};
    ln::algo::CircularDmaReader ring;
    REQUIRE(ring.init(storage));

    ring.producer_reset();
    ring.producer_reset();
    REQUIRE(ring.get_stats().resets == 2);
    REQUIRE(ring.get_stats().overruns == 0);
}
