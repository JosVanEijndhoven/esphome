#pragma once

#include "hdmi_cec.h"

#include "esphome/core/progmem.h"

#if defined(USE_HDMI_CEC_DECODER) && defined(ESPHOME_LOG_HAS_DEBUG)

namespace esphome::hdmi_cec {

/// Writes a one-line text form of a CEC frame for the debug log, from the HDMI 1.4 CEC supplement
/// (vendor names and ARC opcodes as in v4l-utils, audio descriptors as in EDID).
class Decoder final {
 public:
  /// Appends to line from pos; size counts the whole line buffer
  Decoder(const Frame &frame, char *line, size_t size, size_t pos)
      : frame_(frame), line_(line), size_(size), pos_(pos) {}

  /// Decodes the frame and returns the new end of the line
  size_t decode();

  /// The kinds of operand the decoder prints; an opcode lists up to two of them
  enum Operand : uint8_t {
    NONE,
    UNDECODED,  // printed as [.], and decoding stops: its length is not known
    ABORT_REASON,
    AUDIO_FORMAT,  // repeats to the end of the frame, at most 4 times
    AUDIO_STATUS,
    CEC_VERSION,
    DEVICE_TYPE,
    DISPLAY_CONTROL,
    FEATURE_OPCODE,
    OPTIONAL_PHYSICAL_ADDRESS,  // Off when absent
    PHYSICAL_ADDRESS,
    POWER_STATUS,
    SHORT_AUDIO_DESCRIPTOR,  // repeats to the end of the frame
    SYSTEM_AUDIO_STATUS,
    TEXT,  // the rest of the frame
    UI_COMMAND,
    VENDOR_ID,
  };

 protected:
  /// Appends one operand; false when decoding stops
  bool decode_operand_(Operand operand);
  /// Appends one character without a bounds check: the line has room for the longest text
  void append_char_(char c);
  /// Appends "[name]" for a string in flash
  void append_name_(ProgmemStr name);
  void append_physical_address_();
  void append_short_audio_descriptor_();
  void append_text_();

  const Frame &frame_;
  char *const line_;
  const size_t size_;
  size_t pos_;
  size_t offset_{2};  // the next operand byte, after the header and the opcode
};

}  // namespace esphome::hdmi_cec

#endif
