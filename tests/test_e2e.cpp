/**
 * @file test_e2e.cpp
 * @brief Unit tests for E2E (End-to-End) Protection mechanism.
 */

#include "safety/E2EProtection.hpp"
#include <iostream>
#include <cassert>

static int tests_passed = 0;
static int tests_total  = 0;

#define TEST(name) \
    do { tests_total++; std::cout << "  [TEST] " << name << "... "; } while(0)
#define PASS() \
    do { tests_passed++; std::cout << "PASS" << std::endl; } while(0)
#define ASSERT_TRUE(expr) \
    do { if (!(expr)) { std::cout << "FAIL" << std::endl; return; } } while(0)
#define ASSERT_EQ(a, b) \
    do { if ((a) != (b)) { std::cout << "FAIL (" << (int)(a) << " != " << (int)(b) << ")" << std::endl; return; } } while(0)

void test_crc_deterministic() {
    TEST("CRC-8 is deterministic");
    adas::uint8 data[] = {1, 2, 3};
    adas::uint8 crc1 = adas::E2EChecker::compute_crc8(data, 3);
    adas::uint8 crc2 = adas::E2EChecker::compute_crc8(data, 3);
    ASSERT_EQ(crc1, crc2);
    PASS();
}

void test_crc_changes_with_data() {
    TEST("CRC-8 changes with different data");
    adas::uint8 data1[] = {1, 2, 3};
    adas::uint8 data2[] = {1, 2, 4};
    adas::uint8 crc1 = adas::E2EChecker::compute_crc8(data1, 3);
    adas::uint8 crc2 = adas::E2EChecker::compute_crc8(data2, 3);
    ASSERT_TRUE(crc1 != crc2);
    PASS();
}

void test_e2e_first_message_accepted() {
    TEST("E2E accepts first message");
    adas::E2EChecker checker;
    adas::uint8 data[] = {10, 20, 30};
    ASSERT_TRUE(checker.check(0, data, 3, adas::E2EChecker::message_crc(0, data, 3)));
    PASS();
}

void test_e2e_sequential_messages() {
    TEST("E2E accepts sequential messages");
    adas::E2EChecker checker;
    adas::uint8 data[] = {10, 20, 30};
    for (adas::uint8 counter = 0; counter < 3; ++counter) {
        ASSERT_TRUE(checker.check(counter, data, 3, adas::E2EChecker::message_crc(counter, data, 3)));
    }
    PASS();
}

void test_e2e_wrong_crc_rejected() {
    TEST("E2E rejects wrong CRC");
    adas::E2EChecker checker;
    adas::uint8 data[] = {10, 20, 30};
    ASSERT_TRUE(!checker.check(0, data, 3, 0xAA));  // Wrong CRC
    PASS();
}

void test_e2e_counter_jump_rejected() {
    TEST("E2E rejects counter jump");
    adas::E2EChecker checker;
    adas::uint8 data[] = {10, 20, 30};
    ASSERT_TRUE(checker.check(0, data, 3, adas::E2EChecker::message_crc(0, data, 3)));
    ASSERT_TRUE(!checker.check(5, data, 3, adas::E2EChecker::message_crc(5, data, 3)));   // Counter jump
    PASS();
}

void test_e2e_reset() {
    TEST("E2E reset works");
    adas::E2EChecker checker;
    adas::uint8 data[] = {10, 20, 30};
    checker.check(0, data, 3, adas::E2EChecker::message_crc(0, data, 3));
    checker.check(1, data, 3, adas::E2EChecker::message_crc(1, data, 3));
    checker.reset();
    ASSERT_TRUE(checker.check(0, data, 3, adas::E2EChecker::message_crc(0, data, 3)));   // Should accept as first message
    PASS();
}

void test_crc_reference_value() {
    TEST("CRC-8 matches the published SAE J1850 check value");
    const char* text = "123456789";
    ASSERT_EQ(adas::E2EChecker::compute_crc8(reinterpret_cast<const adas::uint8*>(text), 9), 0x4B);
    PASS();
}

void test_protected_packets_roundtrip() {
    TEST("Protected packets are accepted, also across the counter wrap");
    adas::E2EProtector sender;
    adas::E2EChecker   receiver;
    for (int i = 0; i < 40; ++i) {
        adas::ControlCommand cmd;
        cmd.accel = 0.1f * static_cast<float>(i);
        ASSERT_TRUE(receiver.check(sender.protect(cmd)));
    }
    PASS();
}

void test_corrupted_and_lost_packets() {
    TEST("Corrupted, repeated and lost packets are rejected");
    adas::E2EProtector sender;
    adas::E2EChecker   receiver;
    adas::ControlCommand cmd;
    cmd.accel = -2.0f;

    const auto first = sender.protect(cmd);
    ASSERT_TRUE(receiver.check(first));
    ASSERT_TRUE(!receiver.check(first));                  // repeated

    adas::E2EChecker fresh;
    ASSERT_TRUE(fresh.check(sender.protect(cmd)));
    auto corrupt = sender.protect(cmd);
    corrupt.payload.accel = 3.0f;
    ASSERT_TRUE(!fresh.check(corrupt));                   // payload changed in transit

    adas::E2EChecker other;
    ASSERT_TRUE(other.check(sender.protect(cmd)));
    sender.protect(cmd);                                  // lost
    ASSERT_TRUE(!other.check(sender.protect(cmd)));
    ASSERT_TRUE(other.check(sender.protect(cmd)));        // resynchronised
    PASS();
}

void test_corrupted_counter() {
    TEST("A repeated packet with a bit error in its counter is not taken for a new one");
    for (int bit = 0; bit < 4; ++bit) {
        adas::E2EProtector sender;
        adas::E2EChecker   receiver;
        const auto first = sender.protect(adas::ControlCommand{});
        ASSERT_TRUE(receiver.check(first));
        auto again = first;
        again.sequence_counter = static_cast<adas::uint8>(again.sequence_counter ^ (1 << bit));
        ASSERT_TRUE(!receiver.check(again));
        ASSERT_TRUE(receiver.check(sender.protect(adas::ControlCommand{})));   // the next genuine one still passes
    }
    PASS();
}

int main() {
    std::cout << "═══ E2E Protection Unit Tests ═══" << std::endl;

    test_crc_deterministic();
    test_crc_changes_with_data();
    test_e2e_first_message_accepted();
    test_e2e_sequential_messages();
    test_e2e_wrong_crc_rejected();
    test_e2e_counter_jump_rejected();
    test_e2e_reset();
    test_crc_reference_value();
    test_protected_packets_roundtrip();
    test_corrupted_and_lost_packets();
    test_corrupted_counter();

    std::cout << "\n" << tests_passed << "/" << tests_total << " tests passed." << std::endl;
    return (tests_passed == tests_total) ? 0 : 1;
}
