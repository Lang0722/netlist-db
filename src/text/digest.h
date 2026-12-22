// A digest: 128 bits that stand for a list of numbers and texts, however
// long. It is MurmurHash3 (x64, 128 bits), given one number at a time.
//
// Two lists that differ have the same digest with a chance of about 2^-128,
// so none of 2^32 lists shares its digest with another but with a chance of
// about 2^-65. The users take equal digests for equal lists.
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string_view>

namespace spice {

class Digest {
  public:
    void add(std::uint64_t number) {
        if (length_++ % 2 == 0) {
            a_ ^= rotated(number * kFirst, 31) * kSecond;
            a_ = (rotated(a_, 27) + b_) * 5 + 0x52dce729;
        } else {
            b_ ^= rotated(number * kSecond, 33) * kFirst;
            b_ = (rotated(b_, 31) + a_) * 5 + 0x38495ab5;
        }
    }
    // Its length, then its bytes, by eights
    void add(std::string_view text) {
        add(std::uint64_t{text.size()});
        for (std::size_t at = 0; at < text.size(); at += 8) {
            std::uint64_t bytes = 0;
            std::memcpy(&bytes, text.data() + at, text.size() - at < 8 ? text.size() - at : 8);
            add(bytes);
        }
    }
    void add_pointer(const void* pointer) { add(reinterpret_cast<std::uintptr_t>(pointer)); }

    // Of the list so far
    struct Value {
        std::uint64_t first = 0;
        std::uint64_t second = 0;
        bool operator==(const Value& other) const {
            return first == other.first && second == other.second;
        }
    };
    Value value() const {
        std::uint64_t a = a_ ^ length_, b = b_ ^ length_;
        a += b;
        b += a;
        a = mixed(a);
        b = mixed(b);
        a += b;
        b += a;
        return Value{a, b};
    }

    // For std::unordered_map
    struct Hash {
        std::size_t operator()(const Value& value) const {
            return static_cast<std::size_t>(value.first);
        }
    };

  private:
    static constexpr std::uint64_t kFirst = 0x87c37b91114253d5;
    static constexpr std::uint64_t kSecond = 0x4cf5ad432745937f;

    static std::uint64_t rotated(std::uint64_t x, int bits) { return x << bits | x >> (64 - bits); }
    static std::uint64_t mixed(std::uint64_t x) {
        x = (x ^ x >> 33) * 0xff51afd7ed558ccd;
        x = (x ^ x >> 33) * 0xc4ceb9fe1a85ec53;
        return x ^ x >> 33;
    }

    std::uint64_t a_ = 0;
    std::uint64_t b_ = 0;
    std::uint64_t length_ = 0; // the numbers added
};

} // namespace spice
