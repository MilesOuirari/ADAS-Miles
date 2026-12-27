#ifndef ADAS_SAFETY_E2E_PROTECTION_HPP
#define ADAS_SAFETY_E2E_PROTECTION_HPP

/**
 * @file E2EProtection.hpp
 * @brief End-to-end protection modelled on the AUTOSAR E2E profiles.
 *
 * CRC-8-SAE J1850 over a 4-bit sequence counter and the payload, so that a bit
 * error in either is noticed at once. Protects the control path
 * PlannerSWC (E2EProtector) → EgoVehicleSWC (E2EChecker).
 */

#include "core/TypeDefs.hpp"
#include "data/DataModels.hpp"
#include <cstring>
#include <type_traits>

namespace adas {

class E2EChecker {
public:
    E2EChecker() : expected_counter_(0), first_message_(true) {}

    /**
     * @brief Computes CRC-8 (SAE J1850).
     * Polynomial: 0x1D, Initial: 0xFF, Final XOR: 0xFF
     */
    static uint8 compute_crc8(const uint8* data, size_t length) {
        return update(0xFF, data, length) ^ 0xFF;
    }

    /// The CRC a message carries: over the counter byte followed by the payload.
    static uint8 message_crc(uint8 counter, const uint8* data, size_t length) {
        return update(update(0xFF, &counter, 1), data, length) ^ 0xFF;
    }

    /**
     * @brief Validates the incoming message with CRC + sequence counter.
     * @param received_counter 4-bit sequence counter from sender.
     * @param data Pointer to the payload data.
     * @param len Length of the payload data.
     * @param received_crc CRC sent by the sender, see message_crc().
     * @return true if E2E check passes.
     */
    bool check(uint8 received_counter, const uint8* data, size_t len, uint8 received_crc) {
        // 1. CRC check
        if (message_crc(received_counter, data, len) != received_crc) {
            return false;
        }

        // 2. Sequence counter check (4-bit wrap)
        received_counter &= 0x0F;

        if (first_message_) {
            expected_counter_ = (received_counter + 1) & 0x0F;
            first_message_ = false;
            return true;
        }

        if (received_counter != expected_counter_) {
            // Counter jump — resync but flag this packet as invalid
            expected_counter_ = (received_counter + 1) & 0x0F;
            return false;
        }

        expected_counter_ = (expected_counter_ + 1) & 0x0F;
        return true;
    }

    /// Validates a SafePacket produced by E2EProtector.
    template <typename T>
    bool check(const SafePacket<T>& packet) {
        static_assert(std::is_trivially_copyable_v<T>, "E2E payloads must be trivially copyable");
        uint8 bytes[sizeof(T)];
        std::memcpy(bytes, &packet.payload, sizeof(T));
        return check(packet.sequence_counter, bytes, sizeof(T), packet.crc);
    }

    void reset() {
        first_message_ = true;
        expected_counter_ = 0;
    }

private:
    static uint8 update(uint8 crc, const uint8* data, size_t length) {
        for (size_t i = 0; i < length; ++i) {
            crc ^= data[i];
            for (int j = 0; j < 8; ++j) {
                if (crc & 0x80) {
                    crc = (crc << 1) ^ 0x1D;
                } else {
                    crc <<= 1;
                }
            }
        }
        return crc;
    }

    uint8   expected_counter_;
    boolean first_message_;
};

/// Sending side: stamps payloads with CRC and a rolling 4-bit counter.
class E2EProtector {
public:
    template <typename T>
    SafePacket<T> protect(const T& payload) {
        static_assert(std::is_trivially_copyable_v<T>, "E2E payloads must be trivially copyable");
        SafePacket<T> packet;
        packet.sequence_counter = counter_;
        packet.payload          = payload;
        uint8 bytes[sizeof(T)];
        std::memcpy(bytes, &packet.payload, sizeof(T));
        packet.crc = E2EChecker::message_crc(packet.sequence_counter, bytes, sizeof(T));
        counter_ = static_cast<uint8>((counter_ + 1) & 0x0F);
        return packet;
    }

private:
    uint8 counter_ = 0;
};

} // namespace adas

#endif // ADAS_SAFETY_E2E_PROTECTION_HPP
