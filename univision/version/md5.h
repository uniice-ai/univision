#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <string>
#include <unistd.h>

class Md5 {
 public:
  // 成功：返回 32 位 MD5 字符串
  // 失败：返回 "ERROR: xxx"
  static std::string CurrentExecutableMd5() {
    std::array<char, 4096> path{};

    const ssize_t length =
        readlink("/proc/self/exe", path.data(), path.size() - 1);

    if (length < 0) {
      return "ERROR: cannot resolve /proc/self/exe";
    }

    if (static_cast<std::size_t>(length) >= path.size() - 1) {
      return "ERROR: executable path is too long";
    }

    path[static_cast<std::size_t>(length)] = '\0';

    return CalculateFileMd5(path.data());
  }

 private:
  class Context {
   public:
    void Update(const uint8_t* data, std::size_t size) {
      total_size_ += size;

      while (size > 0) {
        const std::size_t copy_size =
            std::min(size, buffer_.size() - buffer_size_);

        std::memcpy(buffer_.data() + buffer_size_, data, copy_size);

        buffer_size_ += copy_size;
        data += copy_size;
        size -= copy_size;

        if (buffer_size_ == buffer_.size()) {
          Transform(buffer_.data());
          buffer_size_ = 0;
        }
      }
    }

    std::array<uint8_t, 16> Final() {
      const uint64_t bit_length = total_size_ * 8U;

      const uint8_t marker = 0x80;
      Update(&marker, 1);

      const uint8_t zero = 0;
      while (buffer_size_ != 56) {
        Update(&zero, 1);
      }

      std::array<uint8_t, 8> length_bytes{};

      for (std::size_t i = 0; i < length_bytes.size(); ++i) {
        length_bytes[i] =
            static_cast<uint8_t>((bit_length >> (8U * i)) & 0xffU);
      }

      Update(length_bytes.data(), length_bytes.size());

      std::array<uint8_t, 16> digest{};
      const std::array<uint32_t, 4> state = {a_, b_, c_, d_};

      for (std::size_t i = 0; i < state.size(); ++i) {
        for (std::size_t j = 0; j < 4; ++j) {
          digest[i * 4 + j] =
              static_cast<uint8_t>((state[i] >> (8U * j)) & 0xffU);
        }
      }

      return digest;
    }

   private:
    static uint32_t RotateLeft(uint32_t value, uint32_t shift) {
      return (value << shift) | (value >> (32U - shift));
    }

    void Transform(const uint8_t* block) {
      static constexpr std::array<uint32_t, 64> kShift = {
          7, 12, 17, 22, 7, 12, 17, 22,
          7, 12, 17, 22, 7, 12, 17, 22,
          5, 9, 14, 20, 5, 9, 14, 20,
          5, 9, 14, 20, 5, 9, 14, 20,
          4, 11, 16, 23, 4, 11, 16, 23,
          4, 11, 16, 23, 4, 11, 16, 23,
          6, 10, 15, 21, 6, 10, 15, 21,
          6, 10, 15, 21, 6, 10, 15, 21};

      static constexpr std::array<uint32_t, 64> kTable = {
          0xd76aa478, 0xe8c7b756, 0x242070db, 0xc1bdceee,
          0xf57c0faf, 0x4787c62a, 0xa8304613, 0xfd469501,
          0x698098d8, 0x8b44f7af, 0xffff5bb1, 0x895cd7be,
          0x6b901122, 0xfd987193, 0xa679438e, 0x49b40821,
          0xf61e2562, 0xc040b340, 0x265e5a51, 0xe9b6c7aa,
          0xd62f105d, 0x02441453, 0xd8a1e681, 0xe7d3fbc8,
          0x21e1cde6, 0xc33707d6, 0xf4d50d87, 0x455a14ed,
          0xa9e3e905, 0xfcefa3f8, 0x676f02d9, 0x8d2a4c8a,
          0xfffa3942, 0x8771f681, 0x6d9d6122, 0xfde5380c,
          0xa4beea44, 0x4bdecfa9, 0xf6bb4b60, 0xbebfbc70,
          0x289b7ec6, 0xeaa127fa, 0xd4ef3085, 0x04881d05,
          0xd9d4d039, 0xe6db99e5, 0x1fa27cf8, 0xc4ac5665,
          0xf4292244, 0x432aff97, 0xab9423a7, 0xfc93a039,
          0x655b59c3, 0x8f0ccc92, 0xffeff47d, 0x85845dd1,
          0x6fa87e4f, 0xfe2ce6e0, 0xa3014314, 0x4e0811a1,
          0xf7537e82, 0xbd3af235, 0x2ad7d2bb, 0xeb86d391};

      std::array<uint32_t, 16> words{};

      for (std::size_t i = 0; i < words.size(); ++i) {
        words[i] =
            static_cast<uint32_t>(block[i * 4]) |
            (static_cast<uint32_t>(block[i * 4 + 1]) << 8U) |
            (static_cast<uint32_t>(block[i * 4 + 2]) << 16U) |
            (static_cast<uint32_t>(block[i * 4 + 3]) << 24U);
      }

      uint32_t a = a_;
      uint32_t b = b_;
      uint32_t c = c_;
      uint32_t d = d_;

      for (uint32_t i = 0; i < 64; ++i) {
        uint32_t f = 0;
        uint32_t word_index = 0;

        if (i < 16) {
          f = (b & c) | ((~b) & d);
          word_index = i;
        } else if (i < 32) {
          f = (d & b) | ((~d) & c);
          word_index = (5U * i + 1U) % 16U;
        } else if (i < 48) {
          f = b ^ c ^ d;
          word_index = (3U * i + 5U) % 16U;
        } else {
          f = c ^ (b | (~d));
          word_index = (7U * i) % 16U;
        }

        const uint32_t next_d = d;

        d = c;
        c = b;
        b += RotateLeft(
            a + f + kTable[i] + words[word_index],
            kShift[i]);
        a = next_d;
      }

      a_ += a;
      b_ += b;
      c_ += c;
      d_ += d;
    }

    uint32_t a_ = 0x67452301;
    uint32_t b_ = 0xefcdab89;
    uint32_t c_ = 0x98badcfe;
    uint32_t d_ = 0x10325476;

    uint64_t total_size_ = 0;
    std::array<uint8_t, 64> buffer_{};
    std::size_t buffer_size_ = 0;
  };

  static std::string CalculateFileMd5(const std::string& path) {
    std::ifstream input(path, std::ios::binary);

    if (!input) {
      return "ERROR: cannot open file: " + path;
    }

    Context context;
    std::array<char, 64 * 1024> buffer{};

    while (input) {
      input.read(
          buffer.data(),
          static_cast<std::streamsize>(buffer.size()));

      const std::streamsize count = input.gcount();

      if (count > 0) {
        context.Update(
            reinterpret_cast<const uint8_t*>(buffer.data()),
            static_cast<std::size_t>(count));
      }
    }

    if (!input.eof()) {
      return "ERROR: failed while reading file: " + path;
    }

    const auto digest = context.Final();

    std::ostringstream output;
    output << std::hex << std::setfill('0');

    for (uint8_t byte : digest) {
      output << std::setw(2)
             << static_cast<unsigned int>(byte);
    }

    return output.str();
  }

  Md5() = delete;
};