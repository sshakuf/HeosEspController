#pragma once

#include <stddef.h>
#include <string.h>

// Splits a byte stream into lines on a delimiter ("\r" for the receiver's
// control port, "\r\n" for HEOS). A line longer than N-1 bytes is discarded whole.
template <size_t N>
class LineBuffer {
 public:
  explicit LineBuffer(const char* delim) : delim_(delim), delimLen_(strlen(delim)) {}

  // onLine(const char* line) is called once per complete line, without the delimiter.
  template <typename F>
  void feed(const char* data, size_t len, F onLine) {
    for (size_t i = 0; i < len; ++i) {
      if (len_ < N - 1) {
        buf_[len_++] = data[i];
      } else {
        // Full: keep only the tail so the delimiter can still be recognised.
        overflow_ = true;
        memmove(buf_, buf_ + 1, len_ - 1);
        buf_[len_ - 1] = data[i];
      }
      if (len_ >= delimLen_ && memcmp(buf_ + len_ - delimLen_, delim_, delimLen_) == 0) {
        if (!overflow_) {
          buf_[len_ - delimLen_] = '\0';
          onLine(static_cast<const char*>(buf_));
        }
        len_ = 0;
        overflow_ = false;
      }
    }
  }

  void reset() {
    len_ = 0;
    overflow_ = false;
  }

 private:
  const char* delim_;
  size_t delimLen_;
  char buf_[N];
  size_t len_ = 0;
  bool overflow_ = false;
};
