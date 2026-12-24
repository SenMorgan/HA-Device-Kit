// Layer 1: versioned, CRC-protected blobs in two flash slots or one RTC slot
// (Review Focus 4: power loss during a write, never-written storage).

#include <string.h>

#include <unity.h>

#include <hakit/crc32.h>
#include <hakit/persist.h>
#include <hakit/testing/fake_storage.h>

using hakit::eraseStorage;
using hakit::LoadResult;
using hakit::loadBlob;
using hakit::saveBlob;
using hakit::testing::FakeFlash;
using hakit::testing::FakeRtc;

namespace {

struct Settings {
    uint32_t a;
    int16_t b;
    char name[8];
};

struct Smaller {
    uint32_t a;
};

// A larger type would pass on the host and overrun the 4 KB stack of the ESP8266.
static_assert(HAKIT_MAX_BLOB_BYTES == 1024, "the documented default");
static_assert(hakit::detail::blobSizeAllowed(1024) && !hakit::detail::blobSizeAllowed(1025), "the limit");

const uint32_t M = 0x48414B31;
const uint16_t V = 3;

Settings make(uint32_t a, int16_t b, const char* name) {
    Settings s;
    memset(&s, 0, sizeof s);                       // padding bytes are part of the stored image
    s.a = a;
    s.b = b;
    strncpy(s.name, name, sizeof s.name - 1);
    return s;
}

uint32_t sequenceOf(FakeFlash& flash, uint8_t slot) {
    const std::vector<uint8_t>& raw = flash.raw(slot);
    return static_cast<uint32_t>(raw[8]) | static_cast<uint32_t>(raw[9]) << 8 | static_cast<uint32_t>(raw[10]) << 16 |
           static_cast<uint32_t>(raw[11]) << 24;
}

// Rewrites the sequence of a stored blob and repairs its CRC (over the first 12 bytes and the payload).
void setSequence(FakeFlash& flash, uint8_t slot, uint32_t sequence) {
    std::vector<uint8_t>& raw = flash.raw(slot);
    for (int i = 0; i < 4; ++i) raw[8 + i] = static_cast<uint8_t>(sequence >> (8 * i));
    const size_t length = static_cast<size_t>(raw[6]) | static_cast<size_t>(raw[7]) << 8;
    uint32_t crc = hakit::crc32Update(0xFFFFFFFF, raw.data(), 12);
    crc = hakit::crc32Final(hakit::crc32Update(crc, raw.data() + 16, length));
    for (int i = 0; i < 4; ++i) raw[12 + i] = static_cast<uint8_t>(crc >> (8 * i));
}

bool hasMagic(FakeFlash& flash, uint8_t slot) {
    const std::vector<uint8_t>& raw = flash.raw(slot);
    return raw[0] == 0x31 && raw[1] == 0x4B && raw[2] == 0x41 && raw[3] == 0x48;   // little-endian
}

}  // namespace

void setUp() {}
void tearDown() {}

void test_erased_flash_is_empty() {
    FakeFlash flash;
    Settings out = make(7, 7, "keep");
    TEST_ASSERT_EQUAL(LoadResult::Empty, loadBlob(flash, M, V, out));
    TEST_ASSERT_EQUAL_UINT32(7, out.a);            // untouched
    TEST_ASSERT_EQUAL(0, flash.writeCount);
}

void test_garbage_rtc_is_empty_or_corrupt_never_ok() {
    FakeRtc rtc;
    for (int i = 0; i < 100; ++i) {
        rtc.powerLoss();
        Settings out = make(7, 7, "keep");
        const LoadResult result = loadBlob(rtc, M, V, out);
        TEST_ASSERT_TRUE(result == LoadResult::Empty || result == LoadResult::Corrupt);
        TEST_ASSERT_EQUAL_UINT32(7, out.a);
        // Garbage behind a valid-looking magic is not accepted either.
        rtc.raw()[0] = 0x31; rtc.raw()[1] = 0x4B; rtc.raw()[2] = 0x41; rtc.raw()[3] = 0x48;
        const LoadResult withMagic = loadBlob(rtc, M, V, out);
        TEST_ASSERT_TRUE(withMagic == LoadResult::Corrupt || withMagic == LoadResult::VersionMismatch);
        TEST_ASSERT_EQUAL_UINT32(7, out.a);
    }
}

void test_save_then_load_round_trip() {
    FakeFlash flash;
    const Settings in = make(123456789, -42, "blinds");
    TEST_ASSERT_TRUE(saveBlob(flash, M, V, in));
    Settings out = make(0, 0, "");
    TEST_ASSERT_EQUAL(LoadResult::Ok, loadBlob(flash, M, V, out));
    TEST_ASSERT_EQUAL_MEMORY(&in, &out, sizeof in);
    // Header: magic, version, length, sequence, CRC, little-endian.
    TEST_ASSERT_TRUE(hasMagic(flash, 0));
    TEST_ASSERT_EQUAL_HEX8(3, flash.raw(0)[4]);
    TEST_ASSERT_EQUAL_HEX8(0, flash.raw(0)[5]);
    TEST_ASSERT_EQUAL_HEX8(sizeof(Settings), flash.raw(0)[6]);
    TEST_ASSERT_EQUAL_HEX8(0, flash.raw(0)[7]);
    TEST_ASSERT_EQUAL_UINT32(1, sequenceOf(flash, 0));
    TEST_ASSERT_EQUAL_MEMORY(&in, flash.raw(0).data() + 16, sizeof in);
    // Another magic does not see it.
    TEST_ASSERT_EQUAL(LoadResult::Empty, loadBlob(flash, M + 1, V, out));
}

void test_second_save_goes_to_the_other_slot() {
    FakeFlash flash;
    TEST_ASSERT_TRUE(saveBlob(flash, M, V, make(1, 1, "one")));
    TEST_ASSERT_TRUE(saveBlob(flash, M, V, make(2, 2, "two")));
    TEST_ASSERT_TRUE(hasMagic(flash, 0));
    TEST_ASSERT_TRUE(hasMagic(flash, 1));
    TEST_ASSERT_EQUAL_UINT32(1, sequenceOf(flash, 0));
    TEST_ASSERT_EQUAL_UINT32(2, sequenceOf(flash, 1));
    Settings out;
    TEST_ASSERT_EQUAL(LoadResult::Ok, loadBlob(flash, M, V, out));
    TEST_ASSERT_EQUAL_UINT32(2, out.a);
    TEST_ASSERT_TRUE(saveBlob(flash, M, V, make(3, 3, "three")));     // and back to the first
    TEST_ASSERT_EQUAL_UINT32(3, sequenceOf(flash, 0));
    TEST_ASSERT_EQUAL(LoadResult::Ok, loadBlob(flash, M, V, out));
    TEST_ASSERT_EQUAL_UINT32(3, out.a);
    TEST_ASSERT_EQUAL(3, flash.writeCount);
}

void test_identical_save_writes_nothing() {
    FakeFlash flash;
    const Settings s = make(5, 5, "same");
    TEST_ASSERT_TRUE(saveBlob(flash, M, V, s));
    TEST_ASSERT_TRUE(saveBlob(flash, M, V, s));
    TEST_ASSERT_TRUE(saveBlob(flash, M, V, s));
    TEST_ASSERT_EQUAL(1, flash.writeCount);
    flash.failWrites = true;
    TEST_ASSERT_TRUE(saveBlob(flash, M, V, s));    // nothing to write, so nothing can fail
}

void test_torn_write_keeps_the_previous_value() {
    for (int cut = 0; cut <= static_cast<int>(16 + sizeof(Settings)); ++cut) {
        FakeFlash flash;
        const Settings v1 = make(1, 1, "v1");
        const Settings v2 = make(2, 2, "v2");
        TEST_ASSERT_TRUE(saveBlob(flash, M, V, v1));
        flash.tearNextWriteAfter = cut;
        TEST_ASSERT_FALSE(saveBlob(flash, M, V, v2));
        Settings out;
        TEST_ASSERT_EQUAL(LoadResult::Ok, loadBlob(flash, M, V, out));
        // v1, or v2 when the cut came after the last byte: never a mixture.
        TEST_ASSERT_TRUE(memcmp(&out, &v1, sizeof out) == 0 ||
                         (cut == static_cast<int>(16 + sizeof(Settings)) && memcmp(&out, &v2, sizeof out) == 0));
        // The next save repairs the torn slot.
        TEST_ASSERT_TRUE(saveBlob(flash, M, V, v2));
        TEST_ASSERT_EQUAL(LoadResult::Ok, loadBlob(flash, M, V, out));
        TEST_ASSERT_EQUAL_MEMORY(&v2, &out, sizeof out);
    }
}

void test_torn_first_write_is_empty_or_corrupt() {
    for (int cut = 0; cut < static_cast<int>(16 + sizeof(Settings)); ++cut) {
        FakeFlash flash;
        flash.tearNextWriteAfter = cut;
        TEST_ASSERT_FALSE(saveBlob(flash, M, V, make(1, 1, "v1")));
        Settings out = make(7, 7, "keep");
        const LoadResult result = loadBlob(flash, M, V, out);
        TEST_ASSERT_TRUE(result == (cut < 4 ? LoadResult::Empty : LoadResult::Corrupt));
        TEST_ASSERT_EQUAL_UINT32(7, out.a);
    }
}

void test_corrupt_newest_slot_falls_back_to_the_older() {
    FakeFlash flash;
    (void)saveBlob(flash, M, V, make(1, 1, "old"));
    (void)saveBlob(flash, M, V, make(2, 2, "new"));
    flash.corrupt(1, 20);                          // a payload byte of the newest
    Settings out;
    TEST_ASSERT_EQUAL(LoadResult::Ok, loadBlob(flash, M, V, out));
    TEST_ASSERT_EQUAL_UINT32(1, out.a);
    // The next save replaces the corrupt slot, not the good one.
    TEST_ASSERT_TRUE(saveBlob(flash, M, V, make(3, 3, "newer")));
    TEST_ASSERT_EQUAL_UINT32(1, sequenceOf(flash, 0));
    TEST_ASSERT_EQUAL_UINT32(2, sequenceOf(flash, 1));
    TEST_ASSERT_EQUAL(LoadResult::Ok, loadBlob(flash, M, V, out));
    TEST_ASSERT_EQUAL_UINT32(3, out.a);
}

void test_both_slots_corrupt_is_corrupt() {
    FakeFlash flash;
    (void)saveBlob(flash, M, V, make(1, 1, "old"));
    (void)saveBlob(flash, M, V, make(2, 2, "new"));
    flash.corrupt(0, 16);
    flash.corrupt(1, 12);                          // the CRC itself
    Settings out = make(7, 7, "keep");
    TEST_ASSERT_EQUAL(LoadResult::Corrupt, loadBlob(flash, M, V, out));
    TEST_ASSERT_EQUAL_UINT32(7, out.a);
    // Every single-byte corruption of the header or the payload is noticed.
    for (size_t offset = 4; offset < 16 + sizeof(Settings); ++offset) {
        FakeFlash single(1);
        (void)saveBlob(single, M, V, make(1, 1, "x"));
        single.corrupt(0, offset);
        TEST_ASSERT_TRUE(loadBlob(single, M, V, out) != LoadResult::Ok);
    }
}

void test_version_mismatch_is_reported_and_out_is_untouched() {
    FakeFlash flash;
    (void)saveBlob(flash, M, 2, make(1, 1, "v2"));
    Settings out = make(7, 7, "keep");
    TEST_ASSERT_EQUAL(LoadResult::VersionMismatch, loadBlob(flash, M, V, out));
    TEST_ASSERT_EQUAL_UINT32(7, out.a);
    TEST_ASSERT_EQUAL(LoadResult::Ok, loadBlob(flash, M, 2, out));    // the old reader still can
    // The new version is saved next to it; the old copy survives until then.
    TEST_ASSERT_TRUE(saveBlob(flash, M, V, make(9, 9, "v3")));
    TEST_ASSERT_TRUE(hasMagic(flash, 0));
    TEST_ASSERT_TRUE(hasMagic(flash, 1));
    TEST_ASSERT_EQUAL(LoadResult::Ok, loadBlob(flash, M, V, out));
    TEST_ASSERT_EQUAL_UINT32(9, out.a);
    TEST_ASSERT_EQUAL(LoadResult::Ok, loadBlob(flash, M, 2, out));
    TEST_ASSERT_EQUAL_UINT32(1, out.a);
    TEST_ASSERT_TRUE(saveBlob(flash, M, V, make(10, 10, "v3b")));     // now the old one is replaced
    TEST_ASSERT_EQUAL(LoadResult::VersionMismatch, loadBlob(flash, M, 2, out));
}

void test_wrong_length_is_corrupt() {
    FakeFlash flash;
    Smaller small = {5};
    TEST_ASSERT_TRUE(saveBlob(flash, M, V, small));
    Settings out = make(7, 7, "keep");
    TEST_ASSERT_EQUAL(LoadResult::Corrupt, loadBlob(flash, M, V, out));
    TEST_ASSERT_EQUAL_UINT32(7, out.a);
}

void test_failed_write_returns_false() {
    FakeFlash flash;
    flash.failWrites = true;
    TEST_ASSERT_FALSE(saveBlob(flash, M, V, make(1, 1, "x")));
    Settings out;
    TEST_ASSERT_EQUAL(LoadResult::Empty, loadBlob(flash, M, V, out));
    // A value that does not fit the slot is refused without a write.
    FakeFlash tiny(2, 16 + sizeof(Settings) - 1);
    TEST_ASSERT_FALSE(saveBlob(tiny, M, V, make(1, 1, "x")));
    TEST_ASSERT_EQUAL(0, tiny.writeCount);
    TEST_ASSERT_EQUAL(LoadResult::Empty, loadBlob(tiny, M, V, out));
}

void test_single_slot_storage_overwrites() {
    FakeRtc rtc;
    Settings out;
    TEST_ASSERT_TRUE(saveBlob(rtc, M, V, make(1, 1, "one")));
    TEST_ASSERT_TRUE(saveBlob(rtc, M, V, make(2, 2, "two")));
    TEST_ASSERT_EQUAL(LoadResult::Ok, loadBlob(rtc, M, V, out));
    TEST_ASSERT_EQUAL_UINT32(2, out.a);
    TEST_ASSERT_TRUE(saveBlob(rtc, M, V, make(2, 2, "two")));
    TEST_ASSERT_EQUAL(2, rtc.writeCount);
    rtc.powerLoss();
    TEST_ASSERT_TRUE(loadBlob(rtc, M, V, out) != LoadResult::Ok);

    uint8_t memory[64];
    memset(memory, 0xA5, sizeof memory);           // RTC_NOINIT memory after power-on
    hakit::BufferStorage buffer(memory, sizeof memory);
    TEST_ASSERT_EQUAL(1, buffer.slots());
    TEST_ASSERT_EQUAL(64, static_cast<int>(buffer.capacity()));
    TEST_ASSERT_EQUAL(LoadResult::Empty, loadBlob(buffer, M, V, out));
    TEST_ASSERT_TRUE(saveBlob(buffer, M, V, make(4, 4, "buf")));
    TEST_ASSERT_EQUAL(LoadResult::Ok, loadBlob(buffer, M, V, out));
    TEST_ASSERT_EQUAL_UINT32(4, out.a);
    hakit::BufferStorage again(memory, sizeof memory);                // after a reset: the same memory
    TEST_ASSERT_EQUAL(LoadResult::Ok, loadBlob(again, M, V, out));
    uint8_t byte;
    TEST_ASSERT_FALSE(buffer.read(1, &byte, 1));
    TEST_ASSERT_FALSE(buffer.read(0, memory, 65));
    TEST_ASSERT_FALSE(buffer.write(0, memory, 65));
}

void test_sequence_wraps() {
    FakeFlash flash;
    (void)saveBlob(flash, M, V, make(1, 1, "a"));        // slot 0, sequence 1
    (void)saveBlob(flash, M, V, make(2, 2, "b"));        // slot 1, sequence 2
    // Move both sequences to just below the wrap, keeping the CRCs valid.
    Settings out;
    setSequence(flash, 0, 0xFFFFFFFEu);
    setSequence(flash, 1, 0xFFFFFFFFu);
    TEST_ASSERT_EQUAL(LoadResult::Ok, loadBlob(flash, M, V, out));
    TEST_ASSERT_EQUAL_UINT32(2, out.a);
    TEST_ASSERT_TRUE(saveBlob(flash, M, V, make(3, 3, "c")));         // slot 0, sequence 0
    TEST_ASSERT_EQUAL_UINT32(0, sequenceOf(flash, 0));
    TEST_ASSERT_EQUAL(LoadResult::Ok, loadBlob(flash, M, V, out));
    TEST_ASSERT_EQUAL_UINT32(3, out.a);            // 0 is newer than 0xFFFFFFFF
    TEST_ASSERT_TRUE(saveBlob(flash, M, V, make(4, 4, "d")));         // slot 1, sequence 1
    TEST_ASSERT_EQUAL_UINT32(1, sequenceOf(flash, 1));
    TEST_ASSERT_EQUAL(LoadResult::Ok, loadBlob(flash, M, V, out));
    TEST_ASSERT_EQUAL_UINT32(4, out.a);
}

// One Storage holds one blob. A second magic on the same storage would otherwise take the "free"
// slot first and then overwrite the first blob's only copy.
void test_second_magic_on_the_same_storage_is_refused() {
    const uint32_t other = 0x504F5331;            // "POS1"
    FakeFlash flash;
    TEST_ASSERT_TRUE(saveBlob(flash, M, V, make(1, 2, "set")));
    const int writes = flash.writeCount;
    Smaller position = {77};
    TEST_ASSERT_FALSE(saveBlob(flash, other, 1, position));
    TEST_ASSERT_EQUAL(writes, flash.writeCount);
    TEST_ASSERT_EQUAL(LoadResult::Empty, loadBlob(flash, other, 1, position));
    TEST_ASSERT_TRUE(saveBlob(flash, M, V, make(3, 4, "set")));   // the owner still has both slots
    TEST_ASSERT_TRUE(saveBlob(flash, M, V, make(5, 6, "set")));
    TEST_ASSERT_FALSE(saveBlob(flash, other, 1, position));
    Settings out;
    TEST_ASSERT_EQUAL(LoadResult::Ok, loadBlob(flash, M, V, out));
    TEST_ASSERT_EQUAL_UINT32(5, out.a);
}

void test_second_magic_is_refused_on_a_single_slot_too() {
    FakeRtc rtc(64);
    TEST_ASSERT_TRUE(saveBlob(rtc, M, V, make(1, 2, "rtc")));
    Smaller counter = {9};
    TEST_ASSERT_FALSE(saveBlob(rtc, 0x534D4331, 1, counter));
    Settings out;
    TEST_ASSERT_EQUAL(LoadResult::Ok, loadBlob(rtc, M, V, out));
    TEST_ASSERT_EQUAL_UINT32(1, out.a);
}

// Only an intact blob counts as somebody else's data: garbage and a torn foreign write do not
// lock the storage.
void test_damaged_foreign_blob_does_not_block_saving() {
    FakeFlash flash;
    Smaller position = {77};
    TEST_ASSERT_TRUE(saveBlob(flash, 0x504F5331, 1, position));
    flash.raw(0)[16] ^= 0x01;                     // its payload no longer matches its CRC
    TEST_ASSERT_TRUE(saveBlob(flash, M, V, make(1, 2, "set")));
    Settings out;
    TEST_ASSERT_EQUAL(LoadResult::Ok, loadBlob(flash, M, V, out));
}

// The way out after a changed magic (or a moved RTC range): refused, erased, saved.
void test_erase_storage_lets_a_new_magic_save() {
    FakeFlash flash;
    FakeRtc rtc;
    const Settings old = make(1, 2, "old");
    TEST_ASSERT_TRUE(saveBlob(flash, M, V, old));
    TEST_ASSERT_TRUE(saveBlob(flash, M, V, make(3, 4, "newer")));   // both slots hold a blob
    TEST_ASSERT_TRUE(saveBlob(rtc, M, V, old));
    hakit::Storage* const storages[] = {&flash, &rtc};
    for (hakit::Storage* storage : storages) {
        TEST_ASSERT_FALSE(saveBlob(*storage, M + 1, V, old));
        TEST_ASSERT_TRUE(eraseStorage(*storage));
        Settings out = make(7, 7, "keep");
        TEST_ASSERT_EQUAL(LoadResult::Empty, loadBlob(*storage, M, V, out));
        TEST_ASSERT_EQUAL(LoadResult::Empty, loadBlob(*storage, M + 1, V, out));
        TEST_ASSERT_TRUE(saveBlob(*storage, M + 1, V, make(5, 6, "new")));
        TEST_ASSERT_EQUAL(LoadResult::Ok, loadBlob(*storage, M + 1, V, out));
        TEST_ASSERT_EQUAL_UINT32(5, out.a);
    }
}

void test_erase_storage_reports_a_failure() {
    FakeFlash flash;
    TEST_ASSERT_TRUE(saveBlob(flash, M, V, make(1, 2, "old")));
    flash.failWrites = true;
    TEST_ASSERT_FALSE(eraseStorage(flash));
    FakeFlash tiny(2, 8);                              // too small to hold any blob
    TEST_ASSERT_FALSE(eraseStorage(tiny));
    TEST_ASSERT_EQUAL(0, tiny.writeCount);
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_erased_flash_is_empty);
    RUN_TEST(test_garbage_rtc_is_empty_or_corrupt_never_ok);
    RUN_TEST(test_save_then_load_round_trip);
    RUN_TEST(test_second_save_goes_to_the_other_slot);
    RUN_TEST(test_identical_save_writes_nothing);
    RUN_TEST(test_torn_write_keeps_the_previous_value);
    RUN_TEST(test_torn_first_write_is_empty_or_corrupt);
    RUN_TEST(test_corrupt_newest_slot_falls_back_to_the_older);
    RUN_TEST(test_both_slots_corrupt_is_corrupt);
    RUN_TEST(test_version_mismatch_is_reported_and_out_is_untouched);
    RUN_TEST(test_wrong_length_is_corrupt);
    RUN_TEST(test_failed_write_returns_false);
    RUN_TEST(test_single_slot_storage_overwrites);
    RUN_TEST(test_sequence_wraps);
    RUN_TEST(test_second_magic_on_the_same_storage_is_refused);
    RUN_TEST(test_second_magic_is_refused_on_a_single_slot_too);
    RUN_TEST(test_damaged_foreign_blob_does_not_block_saving);
    RUN_TEST(test_erase_storage_lets_a_new_magic_save);
    RUN_TEST(test_erase_storage_reports_a_failure);
    return UNITY_END();
}
