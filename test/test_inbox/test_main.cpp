// Layer 1: the bounded queue for received commands (Review Focus 3: hostile or odd messages are
// rejected as a whole, nothing overflows).

#include <string.h>

#include <unity.h>

#include <hakit/inbox.h>

namespace {
typedef hakit::Inbox<2, 16, 8> SmallInbox;
const uint8_t* bytes(const char* text) { return reinterpret_cast<const uint8_t*>(text); }
}

void setUp() {}
void tearDown() {}

void test_inbox_fifo_and_nul_termination() {
    SmallInbox inbox;
    SmallInbox::Message m;
    TEST_ASSERT_FALSE(inbox.pop(m));
    TEST_ASSERT_TRUE(inbox.push("d/a/set", bytes("ONxxxx"), 2));     // the payload is not NUL-terminated on the wire
    TEST_ASSERT_TRUE(inbox.push("d/b/set", bytes("12345678"), 8));   // exactly MaxPayload
    TEST_ASSERT_EQUAL(2, static_cast<int>(inbox.size()));
    TEST_ASSERT_TRUE(inbox.pop(m));
    TEST_ASSERT_EQUAL_STRING("d/a/set", m.topic);
    TEST_ASSERT_EQUAL_STRING("ON", m.payload);
    TEST_ASSERT_EQUAL(2, static_cast<int>(m.length));
    TEST_ASSERT_TRUE(inbox.pop(m));
    TEST_ASSERT_EQUAL_STRING("d/b/set", m.topic);
    TEST_ASSERT_EQUAL_STRING("12345678", m.payload);
    TEST_ASSERT_FALSE(inbox.pop(m));
    TEST_ASSERT_EQUAL(0, static_cast<int>(inbox.size()));
    // The ring wraps.
    for (int i = 0; i < 5; ++i) {
        TEST_ASSERT_TRUE(inbox.push("t", bytes("x"), 1));
        TEST_ASSERT_TRUE(inbox.pop(m));
    }
    TEST_ASSERT_EQUAL_UINT32(0, inbox.dropped());
}

void test_inbox_full_drops_and_counts() {
    SmallInbox inbox;
    TEST_ASSERT_TRUE(inbox.push("t", bytes("1"), 1));
    TEST_ASSERT_TRUE(inbox.push("t", bytes("2"), 1));
    TEST_ASSERT_FALSE(inbox.push("t", bytes("3"), 1));
    TEST_ASSERT_EQUAL(2, static_cast<int>(inbox.size()));
    TEST_ASSERT_EQUAL_UINT32(1, inbox.dropped());
    SmallInbox::Message m;
    inbox.pop(m);
    TEST_ASSERT_EQUAL_STRING("1", m.payload);     // the oldest survive
    inbox.clear();
    TEST_ASSERT_EQUAL(0, static_cast<int>(inbox.size()));
    TEST_ASSERT_EQUAL_UINT32(1, inbox.dropped()); // the counter is a diagnostic, clear() keeps it
}

void test_inbox_too_long_payload_or_topic_is_dropped_whole() {
    SmallInbox inbox;
    TEST_ASSERT_FALSE(inbox.push("t", bytes("123456789"), 9));
    TEST_ASSERT_EQUAL(0, static_cast<int>(inbox.size()));
    TEST_ASSERT_EQUAL_UINT32(1, inbox.dropped());
    TEST_ASSERT_FALSE(inbox.push("12345678901234567", bytes("x"), 1));   // 17 characters
    TEST_ASSERT_TRUE(inbox.push("1234567890123456", bytes("x"), 1));     // 16 fit
    TEST_ASSERT_FALSE(inbox.push(nullptr, bytes("x"), 1));
    TEST_ASSERT_FALSE(inbox.push("t", nullptr, 1));
    TEST_ASSERT_EQUAL(1, static_cast<int>(inbox.size()));
    TEST_ASSERT_EQUAL_UINT32(4, inbox.dropped());
}

void test_inbox_keeps_embedded_nul_with_length() {
    SmallInbox inbox;
    const uint8_t payload[3] = {'A', 0, 'B'};
    TEST_ASSERT_TRUE(inbox.push("t", payload, 3));
    SmallInbox::Message m;
    inbox.pop(m);
    TEST_ASSERT_EQUAL(3, static_cast<int>(m.length));
    TEST_ASSERT_EQUAL(1, static_cast<int>(strlen(m.payload)));        // so a caller can reject it
    TEST_ASSERT_EQUAL_MEMORY(payload, m.payload, 3);
    TEST_ASSERT_EQUAL_CHAR('\0', m.payload[3]);
}

void test_inbox_empty_payload_is_kept() {
    SmallInbox inbox;
    TEST_ASSERT_TRUE(inbox.push("d/cover/set", nullptr, 0));         // a retained-clear echo
    SmallInbox::Message m;
    TEST_ASSERT_TRUE(inbox.pop(m));
    TEST_ASSERT_EQUAL(0, static_cast<int>(m.length));
    TEST_ASSERT_EQUAL_STRING("", m.payload);
}

void test_inbox_chunks_reassemble() {
    SmallInbox inbox;
    TEST_ASSERT_TRUE(inbox.pushChunk("d/a/set", bytes("123"), 3, 0, 8));
    TEST_ASSERT_EQUAL(0, static_cast<int>(inbox.size()));             // not visible until complete
    TEST_ASSERT_TRUE(inbox.pushChunk("d/a/set", bytes("456"), 3, 3, 8));
    TEST_ASSERT_TRUE(inbox.pushChunk("d/a/set", bytes("78"), 2, 6, 8));
    TEST_ASSERT_EQUAL(1, static_cast<int>(inbox.size()));
    SmallInbox::Message m;
    inbox.pop(m);
    TEST_ASSERT_EQUAL_STRING("d/a/set", m.topic);
    TEST_ASSERT_EQUAL_STRING("12345678", m.payload);
    TEST_ASSERT_EQUAL(8, static_cast<int>(m.length));
    // A message in one chunk, and an empty one.
    TEST_ASSERT_TRUE(inbox.pushChunk("t", bytes("ON"), 2, 0, 2));
    TEST_ASSERT_TRUE(inbox.pushChunk("u", nullptr, 0, 0, 0));
    TEST_ASSERT_EQUAL(2, static_cast<int>(inbox.size()));
    // Too long in total: refused at the first chunk, the rest is ignored, counted once.
    inbox.clear();
    TEST_ASSERT_FALSE(inbox.pushChunk("t", bytes("12345"), 5, 0, 9));
    TEST_ASSERT_FALSE(inbox.pushChunk("t", bytes("6789"), 4, 5, 9));
    TEST_ASSERT_EQUAL(0, static_cast<int>(inbox.size()));
    TEST_ASSERT_EQUAL_UINT32(1, inbox.dropped());
}

void test_inbox_out_of_order_chunk_drops_the_message() {
    SmallInbox inbox;
    TEST_ASSERT_TRUE(inbox.pushChunk("t", bytes("12"), 2, 0, 6));
    TEST_ASSERT_FALSE(inbox.pushChunk("t", bytes("56"), 2, 4, 6));    // the middle is missing
    TEST_ASSERT_FALSE(inbox.pushChunk("t", bytes("34"), 2, 2, 6));    // too late
    TEST_ASSERT_EQUAL(0, static_cast<int>(inbox.size()));
    TEST_ASSERT_EQUAL_UINT32(1, inbox.dropped());
    // A chunk that would run past the announced total, and another topic in the middle.
    TEST_ASSERT_TRUE(inbox.pushChunk("t", bytes("12"), 2, 0, 3));
    TEST_ASSERT_FALSE(inbox.pushChunk("t", bytes("34"), 2, 2, 3));
    TEST_ASSERT_TRUE(inbox.pushChunk("t", bytes("12"), 2, 0, 4));
    TEST_ASSERT_FALSE(inbox.pushChunk("other", bytes("34"), 2, 2, 4));
    TEST_ASSERT_EQUAL_UINT32(3, inbox.dropped());
    // A new first chunk while one is half done replaces it.
    TEST_ASSERT_TRUE(inbox.pushChunk("t", bytes("12"), 2, 0, 4));
    TEST_ASSERT_TRUE(inbox.pushChunk("t", bytes("ab"), 2, 0, 4));
    TEST_ASSERT_TRUE(inbox.pushChunk("t", bytes("cd"), 2, 2, 4));
    TEST_ASSERT_EQUAL_UINT32(4, inbox.dropped());
    SmallInbox::Message m;
    TEST_ASSERT_TRUE(inbox.pop(m));
    TEST_ASSERT_EQUAL_STRING("abcd", m.payload);
    TEST_ASSERT_FALSE(inbox.pop(m));
}

void test_inbox_reset_partial_discards_half_message() {
    SmallInbox inbox;
    TEST_ASSERT_TRUE(inbox.push("t", bytes("keep"), 4));
    TEST_ASSERT_TRUE(inbox.pushChunk("t", bytes("12"), 2, 0, 4));
    inbox.resetPartial();                                             // the connection was lost
    TEST_ASSERT_FALSE(inbox.pushChunk("t", bytes("34"), 2, 2, 4));
    TEST_ASSERT_EQUAL(1, static_cast<int>(inbox.size()));
    TEST_ASSERT_EQUAL_UINT32(0, inbox.dropped());
    SmallInbox::Message m;
    inbox.pop(m);
    TEST_ASSERT_EQUAL_STRING("keep", m.payload);
}

void test_inbox_chunks_when_full_and_mixed_with_push() {
    SmallInbox inbox;
    inbox.push("t", bytes("1"), 1);
    inbox.push("t", bytes("2"), 1);
    TEST_ASSERT_FALSE(inbox.pushChunk("t", bytes("ab"), 2, 0, 4));    // no free slot
    TEST_ASSERT_FALSE(inbox.pushChunk("t", bytes("cd"), 2, 2, 4));
    TEST_ASSERT_EQUAL_UINT32(1, inbox.dropped());
    SmallInbox::Message m;
    inbox.pop(m);
    // A whole message arriving while a chunked one is half done discards the half.
    TEST_ASSERT_TRUE(inbox.pushChunk("t", bytes("ab"), 2, 0, 4));
    TEST_ASSERT_TRUE(inbox.push("t", bytes("3"), 1));
    TEST_ASSERT_FALSE(inbox.pushChunk("t", bytes("cd"), 2, 2, 4));
    TEST_ASSERT_EQUAL_UINT32(2, inbox.dropped());
    inbox.pop(m);
    TEST_ASSERT_EQUAL_STRING("2", m.payload);
    inbox.pop(m);
    TEST_ASSERT_EQUAL_STRING("3", m.payload);
    TEST_ASSERT_FALSE(inbox.pop(m));
}

// Review gap: a piece that claims another total length belongs to another message.
void test_inbox_chunk_with_changed_total_drops_the_message() {
    hakit::Inbox<> inbox;
    const uint8_t* part = reinterpret_cast<const uint8_t*>("ab");
    TEST_ASSERT_TRUE(inbox.pushChunk("d/x/set", part, 2, 0, 4));
    TEST_ASSERT_FALSE(inbox.pushChunk("d/x/set", part, 2, 2, 6));
    TEST_ASSERT_EQUAL_UINT32(1, inbox.dropped());
    TEST_ASSERT_EQUAL(0, static_cast<int>(inbox.size()));
    TEST_ASSERT_FALSE(inbox.pushChunk("d/x/set", part, 2, 4, 6));   // the rest of it: ignored, not counted again
    TEST_ASSERT_EQUAL_UINT32(1, inbox.dropped());
    TEST_ASSERT_TRUE(inbox.pushChunk("d/x/set", part, 2, 0, 2));    // a whole message afterwards is fine
    TEST_ASSERT_EQUAL(1, static_cast<int>(inbox.size()));
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_inbox_fifo_and_nul_termination);
    RUN_TEST(test_inbox_full_drops_and_counts);
    RUN_TEST(test_inbox_too_long_payload_or_topic_is_dropped_whole);
    RUN_TEST(test_inbox_keeps_embedded_nul_with_length);
    RUN_TEST(test_inbox_empty_payload_is_kept);
    RUN_TEST(test_inbox_chunks_reassemble);
    RUN_TEST(test_inbox_out_of_order_chunk_drops_the_message);
    RUN_TEST(test_inbox_reset_partial_discards_half_message);
    RUN_TEST(test_inbox_chunks_when_full_and_mixed_with_push);
    RUN_TEST(test_inbox_chunk_with_changed_total_drops_the_message);
    return UNITY_END();
}
