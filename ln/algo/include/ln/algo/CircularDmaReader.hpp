// Copyright (c) 2026 Lukas Neverauskis <lukas.neverauskis@gmail.com>
// SPDX-License-Identifier: GPL-2.0-only

#pragma once

#include <algorithm>
#include <atomic>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>

namespace ln::algo {

/**
 * @brief Single consumer view of a ring buffer that is filled by circular DMA
 * (e.g. UART RX). The producer exposes only its write index (head).
 *
 * @note Lock-free. Producer side (producer_*) is for one producer context, the
 * rest for one reader thread. The caller must serialize producer calls (e.g.
 * same IRQ priority, or producer_reset only while the producer is stopped).
 * Unread data is dropped when the producer laps the reader.
 */
class CircularDmaReader {
public:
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
     * @param buffer Size must be a power of two. Must stay valid while in use.
     * @return false if already initialized or the size is invalid.
     */
    bool init(std::span<std::uint8_t> buffer) {
        if (this->is_initialized()) {
            return false;
        }
        if (!std::has_single_bit(buffer.size())) {
            return false;
        }
        this->buf = buffer;
        return true;
    }

    bool is_initialized() const { return !this->buf.empty(); }

    std::span<std::uint8_t> get_buf() const { return this->buf; }

    Stats get_stats() const {
        return {.overruns = this->overruns.load(),
                .resets = this->resets.load()};
    }

    /**
     * @brief Producer event, e.g. UART idle, DMA half/complete. Fewer than a
     * buffer size of bytes may arrive between two calls, else the lap is
     * missed and an overrun goes undetected.
     */
    void producer_update_head(std::size_t head) {
        const auto produced_now = static_cast<std::uint32_t>(
            this->produced.load() +
            ((head - this->last_head) & this->get_mask()));
        this->last_head = head;
        this->produced.store(produced_now);
        const bool overrun = ((produced_now - this->consumed.load()) &
                              RESYNC_COUNTER_MASK) >= this->buf.size();
        if (overrun) {
            if (!this->in_overrun) {
                this->overruns.fetch_add(1);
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
        this->resets.fetch_add(1);
        this->request_resync(aligned);
    }

    /**
     * @param head Current producer write index.
     */
    std::size_t get_available(std::size_t head) {
        this->resync_if_requested();
        return (head - this->consumed.load()) & this->get_mask();
    }

    /**
     * @brief Non-blocking read of up to max bytes.
     *
     * @param head Current producer write index.
     * @return number of bytes copied.
     */
    std::size_t read(std::size_t head, std::uint8_t *data, std::size_t max) {
        const std::size_t n = std::min(this->get_available(head), max);
        if (n == 0) {
            return 0;
        }
        const std::size_t tail = this->consumed.load() & this->get_mask();
        const std::size_t first = std::min(n, this->buf.size() - tail);
        std::memcpy(data, &this->buf[tail], first);
        std::memcpy(data + first, this->buf.data(), n - first);
        this->consumed.fetch_add(static_cast<std::uint32_t>(n));
        return n;
    }

private:
    std::size_t get_mask() const { return this->buf.size() - 1; }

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

    static constexpr std::uint32_t RESYNC_PENDING_BIT = 0x80000000;
    static constexpr std::uint32_t RESYNC_COUNTER_MASK = 0x7FFFFFFF;

    std::span<std::uint8_t> buf;
    // Free-running byte counters: index = counter & mask. produced is advanced
    // only by the producer events, consumed only by the reader.
    std::atomic<std::uint32_t> produced{0};
    std::atomic<std::uint32_t> consumed{0};
    // Pending request: RESYNC_PENDING_BIT | target. The reader takes it once
    // and jumps consumed to the target, so data produced later is kept.
    std::atomic<std::uint32_t> resync{0};
    std::size_t last_head = 0; // producer side only
    bool in_overrun = false;   // producer side only
    std::atomic<std::uint32_t> overruns{0};
    std::atomic<std::uint32_t> resets{0};
};

} // namespace ln::algo
