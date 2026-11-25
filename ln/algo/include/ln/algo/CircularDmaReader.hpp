// Copyright (c) 2026 Lukas Neverauskis <lukas.neverauskis@gmail.com>
// SPDX-License-Identifier: GPL-2.0-only

#pragma once

#include <algorithm>
#include <atomic>
#include <bit>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <utility>

namespace ln::algo {

/**
 * @brief DMA remaining-counter interface.
 *
 * @note get_remaining() may be called concurrently from producer, reader,
 * and ISR contexts. It must have no side effects and return a value in
 * [0, buffer size], where the buffer size is passed to init().
 */
template <typename T>
concept CircularDmaReaderCounter = requires(const T &counter) {
    { counter.get_remaining() } -> std::same_as<std::size_t>;
};

/**
 * @brief Single consumer view of a ring buffer that is filled by circular DMA
 * (e.g. UART RX). The Counter exposes the DMA remaining transfer count.
 *
 * @note Lock-free. Producer side (producer_*()) is for one producer context,
 * the rest for one reader thread. Producer side methods are for one serialized
 * producer context (such as one ISR priority), while reset requires the DMA
 * producer to be stopped. Unread data is dropped when the producer laps the
 * reader.
 */
template <CircularDmaReaderCounter Counter> class CircularDmaReader {
public:
    explicit CircularDmaReader(Counter counter) : counter{counter} {}

    struct Stats {
        /** Times the reader fell a full buffer behind. Consecutive events
         * without the reader catching up count as one. */
        std::uint32_t overruns = 0;
        /** Calls to producer_reset(). */
        std::uint32_t resets = 0;
    };

    /**
     * @brief Initialize the circular DMA reader with the given buffer. Ensure
     * this runs before any producer or reader operations.
     *
     * @param buf A view into the DMA buffer. Size must be a power of two. Must
     * stay valid while in use.
     * @return false if already initialized or the size is invalid.
     */
    bool init(std::span<std::uint8_t> buf) {
        if (this->is_initialized()) {
            return false;
        }
        if (!std::has_single_bit(buf.size())) {
            return false;
        }
        this->buf = buf;
        return true;
    }

    bool is_initialized() const { return !this->buf.empty(); }

    std::span<std::uint8_t> get_buf() const { return this->buf; }

    Stats get_stats() const {
        return {.overruns = this->stats_overruns.load(),
                .resets = this->stats_resets.load()};
    }

    /**
     * @brief Producer event, e.g. UART idle, DMA half/complete. Fewer than a
     * buffer size of bytes may arrive between two calls, else the lap is
     * missed and an overrun goes undetected.
     */
    void producer_update_head() {
        const std::size_t head = this->get_head();
        const auto produced_now = static_cast<std::uint32_t>(
            this->produced.load() +
            ((head - this->last_head) & this->get_mask()));
        this->last_head = head;
        this->produced.store(produced_now);
        const bool overrun = ((produced_now - this->consumed.load()) &
                              RESYNC_COUNTER_MASK) >= this->buf.size();
        if (overrun) {
            if (!this->in_overrun) {
                this->stats_overruns.fetch_add(1);
            }
            this->request_resync(produced_now);
        }
        this->in_overrun = overrun;
    }

    /**
     * @brief Producer restarted writing at index 0. Data produced before this
     * call is dropped.
     */
    void producer_reset() {
        const auto m = static_cast<std::uint32_t>(this->get_mask());
        const std::uint32_t aligned = (this->produced.load() + m) & ~m;
        this->produced.store(aligned);
        this->last_head = 0;
        this->in_overrun = false;
        this->stats_resets.fetch_add(1);
        this->request_resync(aligned);
    }

    std::size_t get_available() {
        while (true) {
            this->resync_if_requested();
            const std::size_t head = this->get_head();
            const std::uint32_t consumed = this->consumed.load();
            if ((this->resync.load() & RESYNC_PENDING_BIT) == 0) {
                return (head - consumed) & this->get_mask();
            }
        }
    }

    /**
     * @brief Non-blocking read of up to out.size() bytes.
     *
     * @note If the producer laps the reader during the copy, the copied bytes
     * may be corrupt. This is only detected as an overrun at the next producer
     * event.
     *
     * @return number of bytes copied.
     */
    std::size_t read(std::span<std::uint8_t> out) {
        const std::size_t n = std::min(this->get_available(), out.size());
        if (n == 0) {
            return 0;
        }
        const std::size_t tail = this->consumed.load() & this->get_mask();
        const std::size_t first = std::min(n, this->buf.size() - tail);
        std::memcpy(out.data(), &this->buf[tail], first);
        std::memcpy(out.data() + first, this->buf.data(), n - first);
        this->consumed.fetch_add(static_cast<std::uint32_t>(n));
        return n;
    }

private:
    std::size_t get_mask() const { return this->buf.size() - 1; }

    std::size_t get_head() const {
        return (this->buf.size() - this->counter.get_remaining()) &
               this->get_mask();
    }

    void request_resync(std::uint32_t drop_to) {
        this->resync.store(RESYNC_PENDING_BIT |
                           (drop_to & RESYNC_COUNTER_MASK));
    }

    void resync_if_requested() {
        const std::uint32_t request = this->resync.exchange(0);
        if ((request & RESYNC_PENDING_BIT) != 0) {
            this->consumed.store(request & RESYNC_COUNTER_MASK);
        }
    }

    Counter counter;
    std::span<std::uint8_t> buf;

    std::atomic<std::uint32_t> stats_overruns{0};
    std::atomic<std::uint32_t> stats_resets{0};

    // Free-running byte counters: index = counter & mask. A resync clears bit
    // 31 of consumed, so compare the two modulo 2^31.
    std::atomic<std::uint32_t> produced{0};
    std::atomic<std::uint32_t> consumed{0};

    static constexpr std::uint32_t RESYNC_PENDING_BIT = 0x80000000;
    static constexpr std::uint32_t RESYNC_COUNTER_MASK = 0x7FFFFFFF;
    // Pending request: RESYNC_PENDING_BIT | target. The reader takes it once
    // and jumps consumed to the target, so data produced later is kept.
    std::atomic<std::uint32_t> resync{0};

    std::size_t last_head = 0; // producer side only
    bool in_overrun = false;   // producer side only
};

} // namespace ln::algo
