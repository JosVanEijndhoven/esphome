#include "cec_decoder.h"

#if defined(USE_HDMI_CEC_DECODER) && defined(ESPHOME_LOG_HAS_DEBUG)

#include <algorithm>
#include <cinttypes>
#include <cstring>
#include <iterator>
#include <new>
#include <string>
#include <type_traits>

#include "esphome/core/progmem.h"

namespace esphome::hdmi_cec {

using OpcodeDef = Decoder::OpcodeDef;

// The opcode, vendor and UI command tables are written one row per key in constexpr functions that only run at
// compile time; the tables in flash are built from those rows, so a name cannot drift away from its key.

struct OpcodeRow {
  uint8_t key;
  const char *name;
  uint8_t operands[2];
};

struct NamedRow {
  uint32_t key;
  const char *name;
};

/// True when every key is larger than the one before, so the rows are sorted and no key is there twice
template<typename Row, size_t N> static constexpr bool keys_increasing(const std::array<Row, N> &rows) {
  for (size_t i = 1; i < N; i++) {
    if (rows[i - 1].key >= rows[i].key)
      return false;
  }
  return true;
}

/// Names packed NUL-separated into one blob; an index past the end returns the last name. Like a
/// PROGMEM_STRING_TABLE, a blob over 255 bytes has no offsets and is scanned.
template<size_t SIZE, size_t COUNT, size_t MAX> struct PackedNames {
  static_assert(COUNT > 0 && COUNT <= 255);
  static constexpr bool INDEXED = SIZE <= UINT8_MAX;
  static constexpr size_t MAX_LENGTH = MAX;
  std::array<char, SIZE> blob;
  struct NoOffsets {};
  [[no_unique_address]] std::conditional_t<INDEXED, std::array<uint8_t, COUNT>, NoOffsets> offsets;

  ProgmemStr get(size_t idx) const {
    if (idx >= COUNT)
      idx = COUNT - 1;
    const char *name;
    if constexpr (INDEXED) {
      name = &this->blob[progmem_read_byte(&this->offsets[idx])];
    } else {
      name = progmem_skip_strings(this->blob.data(), static_cast<uint8_t>(idx));
    }
    // std::launder stops the analysis that wrongly finds the name not NUL-terminated
    return reinterpret_cast<ProgmemStr>(std::launder(name));
  }
};

template<size_t N> static constexpr size_t names_blob_size(const std::array<const char *, N> &names) {
  size_t size = 0;
  for (const char *name : names)
    size += std::char_traits<char>::length(name) + 1;
  return size;
}

template<size_t N> static constexpr size_t names_max_length(const std::array<const char *, N> &names) {
  size_t max = 0;
  for (const char *name : names)
    max = std::max(max, std::char_traits<char>::length(name));
  return max;
}

/// Packs the names NAMES() returns, in that order
template<auto NAMES> static constexpr auto pack_names() {
  constexpr auto names = NAMES();
  PackedNames<names_blob_size(names), names.size(), names_max_length(names)> packed{};
  size_t pos = 0;
  for (size_t i = 0; i < names.size(); i++) {
    if constexpr (decltype(packed)::INDEXED)
      packed.offsets[i] = static_cast<uint8_t>(pos);
    for (const char *c = names[i]; *c != '\0'; c++)
      packed.blob[pos++] = *c;
    packed.blob[pos++] = '\0';
  }
  return packed;
}

/// The names of the rows in order, then the extra names (a fallback for a key that has no row)
template<typename Row, size_t N, typename... Extra>
static constexpr auto names_of(const std::array<Row, N> &rows, Extra... extra) {
  std::array<const char *, N + sizeof...(Extra)> names{};
  for (size_t i = 0; i < N; i++)
    names[i] = rows[i].name;
  [[maybe_unused]] size_t pos = N;
  ((names[pos++] = extra), ...);
  return names;
}

/// One name per key from 0 to the last key of ROWS(), filler for a key without a row, then filler again for
/// every key above
template<auto ROWS> static constexpr auto dense_names(const char *filler) {
  constexpr auto rows = ROWS();
  std::array<const char *, rows.back().key + 2> names{};
  names.fill(filler);
  for (const auto &row : rows)
    names[row.key] = row.name;
  return names;
}

// Sorted by opcode
static constexpr auto opcode_rows() {
  return std::to_array<OpcodeRow>({
      {OPCODE_FEATURE_ABORT, "Feature Abort", Decoder::FEATURE_OPCODE, Decoder::ABORT_REASON},
      {OPCODE_IMAGE_VIEW_ON, "Image View On"},
      {OPCODE_TUNER_STEP_INCREMENT, "Tuner Step Increment"},
      {OPCODE_TUNER_STEP_DECREMENT, "Tuner Step Decrement"},
      {OPCODE_TUNER_DEVICE_STATUS, "Tuner Device Status", Decoder::UNDECODED},
      {OPCODE_GIVE_TUNER_DEVICE_STATUS, "Give Tuner Device Status", Decoder::UNDECODED},
      {OPCODE_RECORD_ON, "Record On", Decoder::UNDECODED},
      {OPCODE_RECORD_STATUS, "Record Status", Decoder::UNDECODED},
      {OPCODE_RECORD_OFF, "Record Off"},
      {OPCODE_TEXT_VIEW_ON, "Text View On"},
      {OPCODE_RECORD_TV_SCREEN, "Record TV Screen"},
      {OPCODE_GIVE_DECK_STATUS, "Give Deck Status", Decoder::UNDECODED},
      {OPCODE_DECK_STATUS, "Deck Status", Decoder::UNDECODED},
      {OPCODE_SET_MENU_LANGUAGE, "Set Menu Language", Decoder::UNDECODED},
      {OPCODE_CLEAR_ANALOG_TIMER, "Clear Analogue Timer", Decoder::UNDECODED},
      {OPCODE_SET_ANALOG_TIMER, "Set Analogue Timer", Decoder::UNDECODED},
      {OPCODE_TIMER_STATUS, "Timer Status", Decoder::UNDECODED},
      {OPCODE_STANDBY, "Standby"},
      {OPCODE_PLAY, "Play", Decoder::UNDECODED},
      {OPCODE_DECK_CONTROL, "Deck Control", Decoder::UNDECODED},
      {OPCODE_TIMER_CLEARED_STATUS, "Timer Cleared Status", Decoder::UNDECODED},
      {OPCODE_USER_CONTROL_PRESSED, "User Control Pressed", Decoder::UI_COMMAND},
      {OPCODE_USER_CONTROL_RELEASED, "User Control Released"},
      {OPCODE_GIVE_OSD_NAME, "Give OSD Name"},
      {OPCODE_SET_OSD_NAME, "Set OSD Name", Decoder::TEXT},
      {OPCODE_SET_OSD_STRING, "Set OSD String", Decoder::DISPLAY_CONTROL, Decoder::TEXT},
      {OPCODE_SET_TIMER_PROGRAM_TITLE, "Set Timer Program Title", Decoder::UNDECODED},
      {OPCODE_SYSTEM_AUDIO_MODE_REQUEST, "System Audio Mode Request", Decoder::OPTIONAL_PHYSICAL_ADDRESS},
      {OPCODE_GIVE_AUDIO_STATUS, "Give Audio Status"},
      {OPCODE_SET_SYSTEM_AUDIO_MODE, "Set System Audio Mode", Decoder::SYSTEM_AUDIO_STATUS},
      {OPCODE_REPORT_AUDIO_STATUS, "Report Audio Status", Decoder::AUDIO_STATUS},
      {OPCODE_GIVE_SYSTEM_AUDIO_MODE_STATUS, "Give System Audio Mode Status"},
      {OPCODE_SYSTEM_AUDIO_MODE_STATUS, "System Audio Mode Status", Decoder::SYSTEM_AUDIO_STATUS},
      {OPCODE_ROUTING_CHANGE, "Routing Change", Decoder::PHYSICAL_ADDRESS, Decoder::PHYSICAL_ADDRESS},
      {OPCODE_ROUTING_INFORMATION, "Routing Information", Decoder::PHYSICAL_ADDRESS},
      {OPCODE_ACTIVE_SOURCE, "Active Source", Decoder::PHYSICAL_ADDRESS},
      {OPCODE_GIVE_PHYSICAL_ADDRESS, "Give Physical Address"},
      {OPCODE_REPORT_PHYSICAL_ADDRESS, "Report Physical Address", Decoder::PHYSICAL_ADDRESS, Decoder::DEVICE_TYPE},
      {OPCODE_REQUEST_ACTIVE_SOURCE, "Request Active Source"},
      {OPCODE_SET_STREAM_PATH, "Set Stream Path", Decoder::PHYSICAL_ADDRESS},
      {OPCODE_DEVICE_VENDOR_ID, "Device Vendor ID", Decoder::VENDOR_ID},
      {OPCODE_VENDOR_COMMAND, "Vendor Command", Decoder::UNDECODED},
      {OPCODE_VENDOR_REMOTE_BUTTON_DOWN, "Vendor Remote Button Down", Decoder::UNDECODED},
      {OPCODE_VENDOR_REMOTE_BUTTON_UP, "Vendor Remote Button Up"},
      {OPCODE_GIVE_DEVICE_VENDOR_ID, "Give Device Vendor ID"},
      {OPCODE_MENU_REQUEST, "Menu Request", Decoder::UNDECODED},
      {OPCODE_MENU_STATUS, "Menu Status", Decoder::UNDECODED},
      {OPCODE_GIVE_DEVICE_POWER_STATUS, "Give Device Power Status"},
      {OPCODE_REPORT_POWER_STATUS, "Report Power Status", Decoder::POWER_STATUS},
      {OPCODE_GET_MENU_LANGUAGE, "Get Menu Language"},
      {OPCODE_SELECT_ANALOGUE_SERVICE, "Select Analogue Service", Decoder::UNDECODED},
      {OPCODE_SELECT_DIGITAL_SERVICE, "Select Digital Service", Decoder::UNDECODED},
      {OPCODE_SET_DIGITAL_TIMER, "Set Digital Timer", Decoder::UNDECODED},
      {OPCODE_CLEAR_DIGITAL_TIMER, "Clear Digital Timer", Decoder::UNDECODED},
      {OPCODE_SET_AUDIO_RATE, "Set Audio Rate", Decoder::UNDECODED},
      {OPCODE_INACTIVE_SOURCE, "Inactive Source", Decoder::PHYSICAL_ADDRESS},
      {OPCODE_CEC_VERSION, "CEC Version", Decoder::CEC_VERSION},
      {OPCODE_GET_CEC_VERSION, "Get CEC Version"},
      {OPCODE_VENDOR_COMMAND_WITH_ID, "Vendor Command With ID", Decoder::VENDOR_ID, Decoder::UNDECODED},
      {OPCODE_CLEAR_EXTERNAL_TIMER, "Clear External Timer", Decoder::UNDECODED},
      {OPCODE_SET_EXTERNAL_TIMER, "Set External Timer", Decoder::UNDECODED},
      {OPCODE_REPORT_SHORT_AUDIO_DESCRIPTOR, "Report Short Audio Descriptor", Decoder::SHORT_AUDIO_DESCRIPTOR},
      {OPCODE_REQUEST_SHORT_AUDIO_DESCRIPTOR, "Request Short Audio Descriptor", Decoder::AUDIO_FORMAT},
      {OPCODE_INITIATE_ARC, "Initiate ARC"},
      {OPCODE_REPORT_ARC_INITIATED, "Report ARC Initiated"},
      {OPCODE_REPORT_ARC_TERMINATED, "Report ARC Terminated"},
      {OPCODE_REQUEST_ARC_INITIATION, "Request ARC Initiation"},
      {OPCODE_REQUEST_ARC_TERMINATION, "Request ARC Termination"},
      {OPCODE_TERMINATE_ARC, "Terminate ARC"},
      {OPCODE_CDC_MESSAGE, "CDC Message"},
      {OPCODE_ABORT, "Abort"},
  });
}
static_assert(keys_increasing(opcode_rows()), "opcode rows must be sorted, each opcode once");

static constexpr auto opcode_defs() {
  constexpr auto rows = opcode_rows();
  std::array<OpcodeDef, rows.size()> defs{};
  for (size_t i = 0; i < rows.size(); i++)
    defs[i] = {rows[i].key, {rows[i].operands[0], rows[i].operands[1]}};
  return defs;
}
static constexpr auto opcode_names() { return names_of(opcode_rows(), "?"); }
static constexpr auto OPCODE_DEFS PROGMEM = opcode_defs();
static constexpr auto OPCODE_NAMES PROGMEM = pack_names<opcode_names>();

// Sorted by vendor ID
static constexpr auto vendor_rows() {
  return std::to_array<NamedRow>({
      {0x000039, "Toshiba"}, {0x0000F0, "Samsung"},     {0x0005CD, "Denon"},         {0x000678, "Marantz"},
      {0x000982, "Loewe"},   {0x0009B0, "Onkyo"},       {0x000CB8, "Medion"},        {0x000CE7, "Toshiba"},
      {0x0010FA, "Apple"},   {0x001582, "Pulse Eight"}, {0x001950, "Harman Kardon"}, {0x001A11, "Google"},
      {0x0020C7, "Akai"},    {0x002467, "AOC"},         {0x008045, "Panasonic"},     {0x00903E, "Philips"},
      {0x009053, "Daewoo"},  {0x00A0DE, "Yamaha"},      {0x00D0D5, "Grundig"},       {0x00E036, "Pioneer"},
      {0x00E091, "LG"},      {0x08001F, "Sharp"},       {0x080046, "Sony"},          {0x18C086, "Broadcom"},
      {0x534850, "Sharp"},   {0x6B746D, "Vizio"},       {0x8065E9, "Benq"},          {0x9C645E, "Harman Kardon"},
  });
}
static_assert(keys_increasing(vendor_rows()), "vendor rows must be sorted, each ID once");

static constexpr auto vendor_ids() {
  constexpr auto rows = vendor_rows();
  std::array<uint32_t, rows.size()> ids{};
  for (size_t i = 0; i < rows.size(); i++)
    ids[i] = rows[i].key;
  return ids;
}
static constexpr auto vendor_names() { return names_of(vendor_rows()); }
static constexpr auto VENDOR_IDS PROGMEM = vendor_ids();
static constexpr auto VENDOR_NAMES PROGMEM = pack_names<vendor_names>();

// UI command codes of HDMI 1.4 CEC; a code without a row is Reserved
static constexpr auto ui_command_rows() {
  return std::to_array<NamedRow>({
      {0x00, "Select"},
      {0x01, "Up"},
      {0x02, "Down"},
      {0x03, "Left"},
      {0x04, "Right"},
      {0x05, "Right-Up"},
      {0x06, "Right-Down"},
      {0x07, "Left-Up"},
      {0x08, "Left-Down"},
      {0x09, "Root Menu"},
      {0x0A, "Setup Menu"},
      {0x0B, "Contents Menu"},
      {0x0C, "Favorite Menu"},
      {0x0D, "Exit"},
      {0x10, "Media Top Menu"},
      {0x11, "Media Context-sensitive Menu"},
      {0x1D, "Number Entry Mode"},
      {0x1E, "11"},
      {0x1F, "12"},
      {0x20, "0"},
      {0x21, "1"},
      {0x22, "2"},
      {0x23, "3"},
      {0x24, "4"},
      {0x25, "5"},
      {0x26, "6"},
      {0x27, "7"},
      {0x28, "8"},
      {0x29, "9"},
      {0x2A, "Dot"},
      {0x2B, "Enter"},
      {0x2C, "Clear"},
      {0x2F, "Next Favorite"},
      {0x30, "Channel Up"},
      {0x31, "Channel Down"},
      {0x32, "Previous Channel"},
      {0x33, "Sound Select"},
      {0x34, "Input Select"},
      {0x35, "Display Information"},
      {0x36, "Help"},
      {0x37, "Page Up"},
      {0x38, "Page Down"},
      {0x40, "Power"},
      {0x41, "Volume Up"},
      {0x42, "Volume Down"},
      {0x43, "Mute"},
      {0x44, "Play"},
      {0x45, "Stop"},
      {0x46, "Pause"},
      {0x47, "Record"},
      {0x48, "Rewind"},
      {0x49, "Fast forward"},
      {0x4A, "Eject"},
      {0x4B, "Forward"},
      {0x4C, "Backward"},
      {0x4D, "Stop-Record"},
      {0x4E, "Pause-Record"},
      {0x50, "Angle"},
      {0x51, "Sub picture"},
      {0x52, "Video on Demand"},
      {0x53, "Electronic Program Guide"},
      {0x54, "Timer Programming"},
      {0x55, "Initial Configuration"},
      {0x56, "Select Broadcast Type"},
      {0x57, "Select Sound Presentation"},
      {0x60, "Play Function"},
      {0x61, "Pause-Play Function"},
      {0x62, "Record Function"},
      {0x63, "Pause-Record Function"},
      {0x64, "Stop Function"},
      {0x65, "Mute Function"},
      {0x66, "Restore Volume Function"},
      {0x67, "Tune Function"},
      {0x68, "Select Media Function"},
      {0x69, "Select A/V Input Function"},
      {0x6A, "Select Audio Input Function"},
      {0x6B, "Power Toggle Function"},
      {0x6C, "Power Off Function"},
      {0x6D, "Power On Function"},
      {0x71, "F1 (Blue)"},
      {0x72, "F2 (Red)"},
      {0x73, "F3 (Green)"},
      {0x74, "F4 (Yellow)"},
      {0x75, "F5"},
      {0x76, "Data"},
  });
}
static_assert(keys_increasing(ui_command_rows()), "UI command rows must be sorted, each code once");

static constexpr auto ui_command_names() { return dense_names<ui_command_rows>("Reserved"); }
static constexpr auto UI_COMMAND_NAMES PROGMEM = pack_names<ui_command_names>();

// The last entry is broadcast
PROGMEM_STRING_TABLE(AddressNames, "TV", "RecordingDev1", "RecordingDev2", "Tuner1", "PlaybackDev1", "AudioSystem",
                     "Tuner2", "Tuner3", "PlaybackDev2", "RecordingDev3", "Tuner4", "PlaybackDev3", "Reserved",
                     "Reserved", "SpecificUse", "Unregistered", "All");
PROGMEM_STRING_TABLE(AbortReasons, "Unrecognized opcode", "Not in correct mode to respond", "Cannot provide source",
                     "Invalid operand", "Refused", "Unable to determine", "?");
// Short audio descriptor formats, as in EDID
PROGMEM_STRING_TABLE(AudioFormats, "reserved", "LPCM", "AC3", "MPEG-1", "MP3", "MPEG-2", "AAC", "DTS", "ATRAC", "DSD",
                     "DD+", "DTS-HD", "MAT/Dolby TrueHD", "DST Audio", "WMA Pro", "Extension?", "?");
// Sample rates in kHz, one per bit; bit 7 is reserved
PROGMEM_STRING_TABLE(SampleRates, "32", "44.1", "48", "88.2", "96", "176.4", "192");
PROGMEM_STRING_TABLE(CecVersions, "1.1", "1.2", "1.2a", "1.3", "1.3a", "1.4", "2.0", "2.x", "2.x", "?");
PROGMEM_STRING_TABLE(DeviceTypes, "TV", "Recording Device", "Reserved", "Tuner", "Playback Device", "Audio System",
                     "CEC Switch", "Video Processor", "?");
PROGMEM_STRING_TABLE(DisplayControls, "Default time", "Until cleared", "Clear previous", "Reserved");
PROGMEM_STRING_TABLE(PowerStatuses, "On", "Standby", "Standby->On", "On->Standby", "?");
PROGMEM_STRING_TABLE(SystemAudioStatuses, "Off", "On", "?");
// The longest short audio descriptor: "[MAT/Dolby TrueHD 8ch 32/44.1/48/88.2/96/176.4/192kHz]"; LPCM adds
// " 16/20/24b" to a 4 character name. SampleRates::BLOB_SIZE - 1 is every rate with a '/' between them.
static constexpr size_t SHORT_AUDIO_DESCRIPTOR_LENGTH =
    std::max<size_t>(AudioFormats::MAX_LENGTH, 4 + 10) + 4 + 1 + (SampleRates::BLOB_SIZE - 1) + 3 + 2;
// A frame has 14 operand bytes at most, so 4 descriptors; the address names, " to ", " <" and ">" come first
static_assert(2 * AddressNames::MAX_LENGTH + 4 + 2 + decltype(OPCODE_NAMES)::MAX_LENGTH + 1 +
                  4 * SHORT_AUDIO_DESCRIPTOR_LENGTH <=
              Frame::DECODED_TEXT_LENGTH);
// The next longest operands, those of Feature Abort, fit in the same room
static_assert(decltype(OPCODE_NAMES)::MAX_LENGTH + AbortReasons::MAX_LENGTH + 4 <= 4 * SHORT_AUDIO_DESCRIPTOR_LENGTH);

/// The position of key in a sorted table of N keys, or N when it is not there
template<size_t N, typename F> static size_t find_sorted(uint32_t key, F key_at) {
  size_t low = 0;
  size_t high = N;
  while (low < high) {
    const size_t mid = low + (high - low) / 2;
    const uint32_t mid_key = key_at(mid);
    if (mid_key < key) {
      low = mid + 1;
    } else if (mid_key > key) {
      high = mid;
    } else {
      return mid;
    }
  }
  return N;
}

static size_t find_opcode(uint8_t opcode) {
  return find_sorted<std::size(OPCODE_DEFS)>(opcode,
                                             [](size_t i) { return progmem_read_byte(&OPCODE_DEFS[i].opcode); });
}

void Decoder::append_name_(ProgmemStr name) {
  this->pos_ = buf_append_str(this->line_, this->size_, this->pos_, "[");
  this->pos_ = buf_append_str_p(this->line_, this->size_, this->pos_, reinterpret_cast<const char *>(name));
  this->pos_ = buf_append_str(this->line_, this->size_, this->pos_, "]");
}

void Decoder::append_physical_address_() {
  const uint8_t high = this->frame_.bytes()[this->offset_];
  const uint8_t low = this->frame_.bytes()[this->offset_ + 1];
  this->offset_ += 2;
  this->pos_ = buf_append_printf(this->line_, this->size_, this->pos_, "[%X.%X.%X.%X]", high_nibble(high),
                                 low_nibble(high), high_nibble(low), low_nibble(low));
}

void Decoder::append_short_audio_descriptor_() {
  const auto bytes = this->frame_.bytes();
  const uint8_t format = (bytes[this->offset_] >> 3) & 0x0F;
  const uint8_t channels = (bytes[this->offset_] & 0x07) + 1;
  const uint8_t rates = bytes[this->offset_ + 1] & 0x7F;
  const uint8_t widths = bytes[this->offset_ + 2] & 0x07;
  this->offset_ += 3;

  this->pos_ = buf_append_str(this->line_, this->size_, this->pos_, "[");
  this->pos_ = buf_append_str_p(this->line_, this->size_, this->pos_,
                                reinterpret_cast<const char *>(AudioFormats::get_progmem_str(format)));
  this->pos_ = buf_append_printf(this->line_, this->size_, this->pos_, " %uch", static_cast<unsigned>(channels));
  if (rates != 0) {
    char separator = ' ';
    for (uint8_t bit = 0; bit < SampleRates::COUNT; bit++) {
      if (rates & (1 << bit)) {
        this->pos_ = buf_append_printf(this->line_, this->size_, this->pos_, "%c", separator);
        this->pos_ = buf_append_str_p(this->line_, this->size_, this->pos_,
                                      reinterpret_cast<const char *>(SampleRates::get_progmem_str(bit)));
        separator = '/';
      }
    }
    this->pos_ = buf_append_str(this->line_, this->size_, this->pos_, "kHz");
  }
  if (format == 1 && widths != 0) {  // LPCM: 16, 20 and 24 bit samples
    char separator = ' ';
    for (uint8_t bit = 0; bit < 3; bit++) {
      if (widths & (1 << bit)) {
        this->pos_ = buf_append_printf(this->line_, this->size_, this->pos_, "%c%d", separator, 16 + 4 * bit);
        separator = '/';
      }
    }
    this->pos_ = buf_append_str(this->line_, this->size_, this->pos_, "b");
  }
  this->pos_ = buf_append_str(this->line_, this->size_, this->pos_, "]");
}

// Text from the bus: printable ASCII only, so a newline, an escape or a null cannot break the log line
void Decoder::append_text_() {
  const auto bytes = this->frame_.bytes();
  this->pos_ = buf_append_str(this->line_, this->size_, this->pos_, "[");
  for (; this->offset_ < bytes.size() && this->pos_ + 1 < this->size_; this->offset_++) {
    const uint8_t c = bytes[this->offset_];
    // '"' would end the quoted decode early
    this->line_[this->pos_++] = (c >= 0x20 && c <= 0x7E && c != '"') ? static_cast<char>(c) : '.';
  }
  this->offset_ = bytes.size();
  this->pos_ = buf_append_str(this->line_, this->size_, this->pos_, "]");
}

bool Decoder::decode_operand_(Operand operand) {
  const auto bytes = this->frame_.bytes();
  const size_t left = bytes.size() - this->offset_;
  const uint8_t value = bytes[this->offset_];
  switch (operand) {
    case ABORT_REASON:
      this->offset_++;
      this->append_name_(AbortReasons::get_progmem_str(value));
      return true;
    case AUDIO_FORMAT:
      for (; this->offset_ < bytes.size(); this->offset_++)
        this->append_name_(AudioFormats::get_progmem_str(bytes[this->offset_]));
      return true;
    case AUDIO_STATUS: {
      this->offset_++;
      const uint8_t volume = value & 0x7F;
      // Above 100 is reserved, and 0x7F means the volume is unknown
      if (volume > 100) {
        this->pos_ = buf_append_printf(this->line_, this->size_, this->pos_, "[Mute=%d,Vol=?]", value >> 7);
      } else {
        this->pos_ = buf_append_printf(this->line_, this->size_, this->pos_, "[Mute=%d,Vol=%d%%]", value >> 7, volume);
      }
      return true;
    }
    case CEC_VERSION:
      this->offset_++;
      this->append_name_(CecVersions::get_progmem_str(value));
      return true;
    case DEVICE_TYPE:
      this->offset_++;
      this->append_name_(DeviceTypes::get_progmem_str(value));
      return true;
    case DISPLAY_CONTROL:
      this->offset_++;
      this->append_name_(DisplayControls::get_progmem_str(value >> 6));
      return true;
    case FEATURE_OPCODE:
      this->offset_++;
      this->append_name_(OPCODE_NAMES.get(find_opcode(value)));
      return true;
    case OPTIONAL_PHYSICAL_ADDRESS:
    case PHYSICAL_ADDRESS:
      if (left < 2)
        break;
      this->append_physical_address_();
      return true;
    case POWER_STATUS:
      this->offset_++;
      this->append_name_(PowerStatuses::get_progmem_str(value));
      return true;
    case SHORT_AUDIO_DESCRIPTOR:
      if (left < 3)
        break;
      while (bytes.size() - this->offset_ >= 3)
        this->append_short_audio_descriptor_();
      return true;
    case SYSTEM_AUDIO_STATUS:
      this->offset_++;
      this->append_name_(SystemAudioStatuses::get_progmem_str(value));
      return true;
    case TEXT:
      this->append_text_();
      return true;
    case UI_COMMAND:
      this->offset_++;
      this->append_name_(UI_COMMAND_NAMES.get(value));
      return true;
    case VENDOR_ID: {
      if (left < 3)
        break;
      const uint32_t id = encode_uint24(value, bytes[this->offset_ + 1], bytes[this->offset_ + 2]);
      this->offset_ += 3;
      const size_t index =
          find_sorted<std::size(VENDOR_IDS)>(id, [](size_t i) { return progmem_load(&VENDOR_IDS[i]); });
      if (index < VENDOR_IDS.size()) {
        this->append_name_(VENDOR_NAMES.get(index));
      } else {
        this->pos_ = buf_append_printf(this->line_, this->size_, this->pos_, "[ID=%06" PRIx32 "]", id);
      }
      return true;
    }
    default:  // UNDECODED
      this->pos_ = buf_append_str(this->line_, this->size_, this->pos_, "[.]");
      return false;
  }
  this->pos_ = buf_append_str(this->line_, this->size_, this->pos_, "[?]");
  return false;
}

size_t Decoder::decode() {
  this->pos_ =
      buf_append_str_p(this->line_, this->size_, this->pos_,
                       reinterpret_cast<const char *>(AddressNames::get_progmem_str(this->frame_.initiator_addr())));
  this->pos_ = buf_append_str(this->line_, this->size_, this->pos_, " to ");
  const uint8_t destination = this->frame_.is_broadcast() ? AddressNames::LAST_INDEX : this->frame_.destination_addr();
  this->pos_ = buf_append_str_p(this->line_, this->size_, this->pos_,
                                reinterpret_cast<const char *>(AddressNames::get_progmem_str(destination)));
  if (this->frame_.size() < 2) {
    this->pos_ = buf_append_str(this->line_, this->size_, this->pos_, " Ping");
    return this->pos_;
  }

  const size_t index = find_opcode(this->frame_.opcode());
  this->pos_ = buf_append_str(this->line_, this->size_, this->pos_, " <");
  this->pos_ =
      buf_append_str_p(this->line_, this->size_, this->pos_, reinterpret_cast<const char *>(OPCODE_NAMES.get(index)));
  this->pos_ = buf_append_str(this->line_, this->size_, this->pos_, ">");
  if (index < std::size(OPCODE_DEFS)) {
    for (const uint8_t &operand_ref : OPCODE_DEFS[index].operands) {
      const uint8_t operand = progmem_read_byte(&operand_ref);
      if (operand == NONE)
        break;
      if (this->offset_ >= this->frame_.size()) {
        if (operand == OPTIONAL_PHYSICAL_ADDRESS) {
          this->pos_ = buf_append_str(this->line_, this->size_, this->pos_, "[Off]");
        } else {
          this->pos_ = buf_append_str(this->line_, this->size_, this->pos_, "[?]");
        }
        break;
      }
      if (!this->decode_operand_(static_cast<Operand>(operand)))
        break;
    }
  }

  // The line is sized for the longest text, so this only guards against a table that outgrew it
  if (this->pos_ >= this->size_ - 1) {
    this->pos_ = this->size_ - 1;
    memcpy(this->line_ + this->pos_ - 3, "...", 3);
    this->line_[this->pos_] = '\0';
  }
  return this->pos_;
}

}  // namespace esphome::hdmi_cec

#endif
