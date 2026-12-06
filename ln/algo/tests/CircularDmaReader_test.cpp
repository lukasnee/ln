// Copyright (c) 2026 Lukas Neverauskis <lukas.neverauskis@gmail.com>
// SPDX-License-Identifier: GPL-2.0-only

#include "ln/algo/CircularDmaReader.hpp"

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <functional>
#include <initializer_list>
#include <utility>

namespace {

// Stands in for circular DMA: writes bytes and reports the remaining count like
// hardware.
struct FakeDmaProducer {
    explicit FakeDmaProducer(std::span<std::uint8_t> buffer) : buffer(buffer) {}

    void push(std::initializer_list<std::uint8_t> bytes) {
        for (const auto byte : bytes) {
            this->buffer[this->head] = byte;
            this->head = (this->head + 1) % this->buffer.size();
        }
    }

    std::size_t get_remaining() const {
        return this->buffer.size() - this->head;
    }

    std::span<std::uint8_t> buffer;
    std::size_t head = 0;
};

struct FakeDmaProducerCounter {
    explicit FakeDmaProducerCounter(FakeDmaProducer &producer)
        : producer(producer) {}

    std::size_t get_remaining() const { return producer.get_remaining(); }

    FakeDmaProducer &producer;
};

// Fires fake_isr once right after sampling, like an IRQ preempting the reader.
struct FakePreemptedCounter {
    std::size_t get_remaining() const {
        const std::size_t remaining = this->producer.get_remaining();
        const auto fn = std::exchange(this->fake_isr, nullptr);
        if (fn) {
            fn();
        }
        return remaining;
    }

    FakeDmaProducer &producer;
    std::function<void()> &fake_isr;
};

} // namespace

TEST_CASE("init rejects non power of two size",
          "[ln::algo::CircularDmaReader]") {
    std::array<std::uint8_t, 6> storage{};
    FakeDmaProducer producer{storage};
    ln::algo::CircularDmaReader cdma_reader{FakeDmaProducerCounter(producer)};
    REQUIRE_FALSE(cdma_reader.init(storage));
}

TEST_CASE("init rejects a second call", "[ln::algo::CircularDmaReader]") {
    std::array<std::uint8_t, 8> storage{};
    std::array<std::uint8_t, 4> other{};
    FakeDmaProducer producer{storage};
    ln::algo::CircularDmaReader cdma_reader{FakeDmaProducerCounter(producer)};
    REQUIRE(cdma_reader.init(storage));
    REQUIRE_FALSE(cdma_reader.init(other));
    REQUIRE(cdma_reader.get_buf().data() == storage.data());
}

TEST_CASE("read returns bytes in order", "[ln::algo::CircularDmaReader]") {
    std::array<std::uint8_t, 8> storage{};
    FakeDmaProducer producer{storage};
    ln::algo::CircularDmaReader cdma_reader{FakeDmaProducerCounter(producer)};
    REQUIRE(cdma_reader.init(storage));

    REQUIRE(cdma_reader.get_available() == 0);
    producer.push({1, 2, 3});
    cdma_reader.producer_update_head();
    REQUIRE(cdma_reader.get_available() == 3);

    std::array<std::uint8_t, 4> out{};
    REQUIRE(cdma_reader.read(out) == 3);
    REQUIRE(out[0] == 1);
    REQUIRE(out[1] == 2);
    REQUIRE(out[2] == 3);
    REQUIRE(cdma_reader.get_available() == 0);
}

TEST_CASE("get_available follows live head without an event",
          "[ln::algo::CircularDmaReader]") {
    std::array<std::uint8_t, 8> storage{};
    FakeDmaProducer producer{storage};
    ln::algo::CircularDmaReader cdma_reader{FakeDmaProducerCounter(producer)};
    REQUIRE(cdma_reader.init(storage));

    producer.push({1, 2});
    REQUIRE(cdma_reader.get_available() == 2);
}

TEST_CASE("read max limits the copy", "[ln::algo::CircularDmaReader]") {
    std::array<std::uint8_t, 8> storage{};
    FakeDmaProducer producer{storage};
    ln::algo::CircularDmaReader cdma_reader{FakeDmaProducerCounter(producer)};
    REQUIRE(cdma_reader.init(storage));
    producer.push({1, 2, 3});
    cdma_reader.producer_update_head();

    std::array<std::uint8_t, 2> out{};
    REQUIRE(cdma_reader.read(out) == 2);
    REQUIRE(cdma_reader.get_available() == 1);
    REQUIRE(cdma_reader.read(out) == 1);
    REQUIRE(out[0] == 3);
}

TEST_CASE("read handles wrap around", "[ln::algo::CircularDmaReader]") {
    std::array<std::uint8_t, 4> storage{};
    FakeDmaProducer producer{storage};
    ln::algo::CircularDmaReader cdma_reader{FakeDmaProducerCounter(producer)};
    REQUIRE(cdma_reader.init(storage));
    std::array<std::uint8_t, 4> out{};

    producer.push({1, 2, 3});
    cdma_reader.producer_update_head();
    REQUIRE(cdma_reader.read(out) == 3);

    producer.push({4, 5, 6});
    cdma_reader.producer_update_head();
    REQUIRE(cdma_reader.read(out) == 3);
    REQUIRE(out[0] == 4);
    REQUIRE(out[1] == 5);
    REQUIRE(out[2] == 6);
}

TEST_CASE("overrun drops unread data", "[ln::algo::CircularDmaReader]") {
    std::array<std::uint8_t, 4> storage{};
    FakeDmaProducer producer{storage};
    ln::algo::CircularDmaReader cdma_reader{FakeDmaProducerCounter(producer)};
    REQUIRE(cdma_reader.init(storage));

    producer.push({1, 2, 3});
    cdma_reader.producer_update_head();
    producer.push({4, 5});
    cdma_reader.producer_update_head();
    REQUIRE(cdma_reader.get_stats().overruns == 1);
    REQUIRE(cdma_reader.get_available() == 0);

    producer.push({6, 7});
    std::array<std::uint8_t, 4> out{};
    REQUIRE(cdma_reader.read(out) == 2);
    REQUIRE(out[0] == 6);
    REQUIRE(out[1] == 7);
}

TEST_CASE("overrun rejects a head sampled before resync",
          "[ln::algo::CircularDmaReader]") {
    std::array<std::uint8_t, 4> storage{};
    FakeDmaProducer producer{storage};
    std::function<void()> fake_isr;
    ln::algo::CircularDmaReader cdma_reader{
        FakePreemptedCounter{producer, fake_isr}};
    REQUIRE(cdma_reader.init(storage));
    std::array<std::uint8_t, 4> out{};

    producer.push({1, 2, 3});
    cdma_reader.producer_update_head();
    fake_isr = [&] {
        producer.push({4});
        cdma_reader.producer_update_head();
    };
    REQUIRE(cdma_reader.read(out) == 0);
    REQUIRE(cdma_reader.get_stats().overruns == 1);
    REQUIRE(cdma_reader.get_available() == 0);

    producer.push({5, 6});
    REQUIRE(cdma_reader.read(out) == 2);
    REQUIRE(out[0] == 5);
    REQUIRE(out[1] == 6);
}

TEST_CASE("reset retries a head sampled before resync",
          "[ln::algo::CircularDmaReader]") {
    std::array<std::uint8_t, 4> storage{};
    FakeDmaProducer producer{storage};
    std::function<void()> fake_isr;
    ln::algo::CircularDmaReader cdma_reader{
        FakePreemptedCounter{producer, fake_isr}};
    REQUIRE(cdma_reader.init(storage));
    std::array<std::uint8_t, 4> out{};

    producer.push({1, 2, 3});
    cdma_reader.producer_update_head();
    fake_isr = [&] {
        producer.head = 0;
        cdma_reader.producer_reset();
        producer.push({7, 8});
    };
    REQUIRE(cdma_reader.read(out) == 2);
    REQUIRE(out[0] == 7);
    REQUIRE(out[1] == 8);
}

TEST_CASE("reset drops unread data and realigns",
          "[ln::algo::CircularDmaReader]") {
    std::array<std::uint8_t, 4> storage{};
    FakeDmaProducer producer{storage};
    ln::algo::CircularDmaReader cdma_reader{FakeDmaProducerCounter(producer)};
    REQUIRE(cdma_reader.init(storage));

    producer.push({1, 2});
    cdma_reader.producer_update_head();
    producer.head = 0;
    cdma_reader.producer_reset();
    REQUIRE(cdma_reader.get_available() == 0);

    producer.push({7, 8, 9});
    cdma_reader.producer_update_head();
    std::array<std::uint8_t, 4> out{};
    REQUIRE(cdma_reader.read(out) == 3);
    REQUIRE(out[0] == 7);
    REQUIRE(out[1] == 8);
    REQUIRE(out[2] == 9);
}

TEST_CASE("reset realigns when the reader consumed without an event",
          "[ln::algo::CircularDmaReader]") {
    std::array<std::uint8_t, 4> storage{};
    FakeDmaProducer producer{storage};
    ln::algo::CircularDmaReader cdma_reader{FakeDmaProducerCounter(producer)};
    REQUIRE(cdma_reader.init(storage));
    std::array<std::uint8_t, 4> out{};

    producer.push({1, 2});
    REQUIRE(cdma_reader.read(out) == 2);
    producer.head = 0;
    cdma_reader.producer_reset();
    REQUIRE(cdma_reader.get_available() == 0);

    producer.push({7});
    cdma_reader.producer_update_head();
    REQUIRE(cdma_reader.read(out) == 1);
    REQUIRE(out[0] == 7);
}

TEST_CASE("reset right after an overrun realigns the reader",
          "[ln::algo::CircularDmaReader]") {
    std::array<std::uint8_t, 4> storage{};
    FakeDmaProducer producer{storage};
    ln::algo::CircularDmaReader cdma_reader{FakeDmaProducerCounter(producer)};
    REQUIRE(cdma_reader.init(storage));
    std::array<std::uint8_t, 4> out{};

    producer.push({1, 2, 3});
    cdma_reader.producer_update_head();
    producer.push({4, 5});
    cdma_reader.producer_update_head();
    REQUIRE(cdma_reader.get_stats().overruns == 1);
    // The overrun resync is still pending here.
    producer.head = 0;
    cdma_reader.producer_reset();
    REQUIRE(cdma_reader.get_available() == 0);

    producer.push({7});
    cdma_reader.producer_update_head();
    REQUIRE(cdma_reader.read(out) == 1);
    REQUIRE(out[0] == 7);
}

TEST_CASE("stats count one overrun until the reader catches up",
          "[ln::algo::CircularDmaReader]") {
    std::array<std::uint8_t, 4> storage{};
    FakeDmaProducer producer{storage};
    ln::algo::CircularDmaReader cdma_reader{FakeDmaProducerCounter(producer)};
    REQUIRE(cdma_reader.init(storage));
    std::array<std::uint8_t, 4> out{};

    REQUIRE(cdma_reader.get_stats().overruns == 0);

    producer.push({1, 2, 3});
    cdma_reader.producer_update_head();
    producer.push({4, 5});
    cdma_reader.producer_update_head();
    REQUIRE(cdma_reader.get_stats().overruns == 1);
    producer.push({6});
    cdma_reader.producer_update_head();
    REQUIRE(cdma_reader.get_stats().overruns == 1);

    // Reading applies the resync and drops everything produced so far.
    REQUIRE(cdma_reader.read(out) == 0);

    producer.push({7, 8, 9});
    cdma_reader.producer_update_head();
    REQUIRE(cdma_reader.get_stats().overruns == 1);
    REQUIRE(cdma_reader.read(out) == 3);
    REQUIRE(out[0] == 7);
    REQUIRE(out[1] == 8);
    REQUIRE(out[2] == 9);

    // The reader has caught up, so a new lap behind counts again.
    producer.push({10, 11});
    cdma_reader.producer_update_head();
    REQUIRE(cdma_reader.get_stats().overruns == 1);
    producer.push({12, 13});
    cdma_reader.producer_update_head();
    REQUIRE(cdma_reader.get_stats().overruns == 2);
}

TEST_CASE("stats count resets", "[ln::algo::CircularDmaReader]") {
    std::array<std::uint8_t, 4> storage{};
    FakeDmaProducer producer{storage};
    ln::algo::CircularDmaReader cdma_reader{FakeDmaProducerCounter(producer)};
    REQUIRE(cdma_reader.init(storage));

    cdma_reader.producer_reset();
    cdma_reader.producer_reset();
    REQUIRE(cdma_reader.get_stats().resets == 2);
    REQUIRE(cdma_reader.get_stats().overruns == 0);
}
