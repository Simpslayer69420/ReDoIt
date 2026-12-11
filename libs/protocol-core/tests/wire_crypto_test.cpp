#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <vector>

#include "protocol_core/cbor.hpp"
#include "protocol_core/crypto.hpp"
#include "protocol_core/hash.hpp"
#include "protocol_core/payload.hpp"
#include "protocol_core/wire.hpp"

namespace {

using namespace redoit::protocol_core;

TEST(CryptoAndWireTest, IdentityGenerationSerializationSignAndVerify) {
    const Identity id = generate_identity();
    const auto serialized = serialize_identity(id);
    const auto restored = deserialize_identity(serialized);
    ASSERT_TRUE(restored.has_value());
    EXPECT_EQ(*restored, id);

    Event ev{};
    ev.type = EventType::Post;
    ev.author_id = key_id(id.master.public_key);
    ev.subkey_fp = key_id(id.subkey.public_key);
    ev.t_client = 1733900000ULL;
    ev.payload = encode_post_payload(PostPayload{.title = "Hello", .body = "World"});

    sign_event(ev, id.subkey.private_key);
    EXPECT_TRUE(verify_event_signature(ev, id.subkey.public_key));

    // Tampering with payload must invalidate signature.
    ev.payload.push_back(std::byte{0x01});
    EXPECT_FALSE(verify_event_signature(ev, id.subkey.public_key));

    // Wrong key must fail.
    const Identity other = generate_identity();
    EXPECT_FALSE(verify_event_signature(ev, other.subkey.public_key));
}

TEST(CryptoAndWireTest, DelegationAndRevocationPayloadsVerifyWithMasterKey) {
    const Identity id = generate_identity();
    const Event del_ev = make_delegation_event(id, 1000ULL, 2000ULL);
    const auto del_payload = decode_delegation_payload(del_ev.payload);
    ASSERT_TRUE(del_payload.has_value());
    EXPECT_EQ(key_id(del_payload->master_pub), del_ev.author_id);
    EXPECT_EQ(key_id(del_payload->subkey_pub), del_ev.subkey_fp);
    EXPECT_EQ(del_payload->expires_at, 2000ULL);

    const Hash32 del_digest = delegation_signing_digest(
        del_payload->master_pub,
        del_payload->subkey_pub,
        del_payload->expires_at);
    EXPECT_TRUE(verify_bytes(del_payload->master_pub, del_digest, del_payload->master_sig));

    const Event rev_ev = make_revocation_event(id, key_id(id.subkey.public_key), 1500ULL);
    const auto rev_payload = decode_revocation_payload(rev_ev.payload);
    ASSERT_TRUE(rev_payload.has_value());
    const Hash32 rev_digest =
        revocation_signing_digest(rev_payload->master_pub, rev_payload->revoked_subkey_fp);
    EXPECT_TRUE(verify_bytes(rev_payload->master_pub, rev_digest, rev_payload->master_sig));
}

TEST(CryptoAndWireTest, AllPayloadsRoundTrip) {
    const PostPayload post{.title = "Title", .body = "Body text"};
    EXPECT_EQ(decode_post_payload(encode_post_payload(post)), post);

    const CommentPayload comment{.body = "Nice post!"};
    EXPECT_EQ(decode_comment_payload(encode_comment_payload(comment)), comment);

    for (const std::int8_t v : {std::int8_t{-1}, std::int8_t{0}, std::int8_t{1}}) {
        const VotePayload vote{.value = v};
        EXPECT_EQ(decode_vote_payload(encode_vote_payload(vote)), vote);
    }

    Hash32 target{};
    target.fill(std::byte{0x5A});
    const EndorsePayload endorse{.target_author_id = target};
    EXPECT_EQ(decode_endorse_payload(encode_endorse_payload(endorse)), endorse);

    const ModActionPayload mod{
        .action = ModActionKind::BanUser,
        .target_id = target,
        .reason = "spam",
    };
    EXPECT_EQ(decode_mod_action_payload(encode_mod_action_payload(mod)), mod);
}

TEST(CryptoAndWireTest, AllWireMessagesRoundTrip) {
    const Identity id = generate_identity();
    Event ev{};
    ev.type = EventType::Post;
    ev.author_id = key_id(id.master.public_key);
    ev.subkey_fp = key_id(id.subkey.public_key);
    ev.t_client = 1733900000ULL;
    sign_event(ev, id.subkey.private_key);
    const auto raw_ev = encode_event_signed(ev);

    const PublishMessage pub{.raw_event_cbor = raw_ev};
    const auto dec_pub = decode_wire_message(encode_wire_message(pub));
    ASSERT_TRUE(dec_pub.has_value());
    EXPECT_EQ(std::get<PublishMessage>(*dec_pub), pub);

    Hash32 comm{};
    comm.fill(std::byte{0x12});
    const SubscribeMessage sub{
        .sub_id = "sub-1",
        .filter = SubscriptionFilter{
            .community_id = comm,
            .since = 100ULL,
            .limit = 50ULL,
            .type = EventType::Post,
        },
    };
    const auto dec_sub = decode_wire_message(encode_wire_message(sub));
    ASSERT_TRUE(dec_sub.has_value());
    EXPECT_EQ(std::get<SubscribeMessage>(*dec_sub), sub);

    const UnsubscribeMessage unsub{.sub_id = "sub-1"};
    const auto dec_unsub = decode_wire_message(encode_wire_message(unsub));
    ASSERT_TRUE(dec_unsub.has_value());
    EXPECT_EQ(std::get<UnsubscribeMessage>(*dec_unsub), unsub);

    const AckMessage ack{.event_id = compute_event_id(ev), .accepted = true, .reason = "ok"};
    const auto dec_ack = decode_wire_message(encode_wire_message(ack));
    ASSERT_TRUE(dec_ack.has_value());
    EXPECT_EQ(std::get<AckMessage>(*dec_ack), ack);

    const EventMessage ev_msg{.sub_id = "sub-1", .t_relay = 1733900001ULL, .raw_event_cbor = raw_ev};
    const auto dec_ev_msg = decode_wire_message(encode_wire_message(ev_msg));
    ASSERT_TRUE(dec_ev_msg.has_value());
    EXPECT_EQ(std::get<EventMessage>(*dec_ev_msg), ev_msg);

    const EoseMessage eose{.sub_id = "sub-1"};
    const auto dec_eose = decode_wire_message(encode_wire_message(eose));
    ASSERT_TRUE(dec_eose.has_value());
    EXPECT_EQ(std::get<EoseMessage>(*dec_eose), eose);

    const PolicyMessage policy{
        .min_pow = {{EventType::Post, 8U}, {EventType::Vote, 12U}},
    };
    const auto dec_policy = decode_wire_message(encode_wire_message(policy));
    ASSERT_TRUE(dec_policy.has_value());
    EXPECT_EQ(std::get<PolicyMessage>(*dec_policy), policy);
}

}  // namespace
